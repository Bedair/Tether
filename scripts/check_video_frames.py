#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Frame check of the rendered demo video (docs/PLAN.md VIDEO.7).

  check_video_frames.py [--video release/tether-demo.mp4] [--srt release/captions.srt] [--frames DIR]

1. Extracts frames from the MP4: one per second plus one just after every scene change and every caption
   change (times from docs/DEMO_SCRIPT.md and the SRT), into DIR (default build/video/frames/).
2. Cut-off text: in every frame, no text or line pixels within 14 px of the left or right edge (everything
   that is not the background or a bar colour counts as ink).
3. Private data: every text that can appear in a frame (terminal recordings, captions, the strings drawn
   by scripts/render_video.py) is searched for the host user name, e-mail addresses, host paths
   (/home/...), the host name, and IPv4 addresses outside the QEMU test bridge 192.168.122.0/24. The
   repository URL github.com/Bedair/Tether on the end card is the one allowed use of the account name.
4. Claims: every caption sentence occurs verbatim in docs/CLAIMS_AUDIT.md (with its evidence and status).
5. Contact sheets (DIR/sheet-NN.png, 16 frames each, with their times) for a visual check by a person.
Prints one line per check and exits 1 on any failure.
"""
import argparse
import getpass
import ipaddress
import json
import os
import re
import shutil
import socket
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import video_timeline as vt  # noqa: E402

ROOT = vt.ROOT
BACKGROUNDS = [(26, 26, 25), (36, 37, 38)]
ALLOWED = ["github.com/Bedair/Tether"]


def ffmpeg():
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        return shutil.which("ffmpeg") or sys.exit("frames: no ffmpeg. fix: pip install --user imageio-ffmpeg")


def srt_cues(path):
    cues = []
    with open(path, encoding="utf-8") as f:
        for block in f.read().strip().split("\n\n"):
            lines = block.split("\n")
            m = re.match(r"(\d+):(\d+):(\d+),(\d+) --> (\d+):(\d+):(\d+),(\d+)", lines[1])
            t = [int(x) for x in m.groups()]
            cues.append((t[0] * 3600 + t[1] * 60 + t[2] + t[3] / 1000, t[4] * 3600 + t[5] * 60 + t[6] + t[7] / 1000,
                         " ".join(lines[2:])))
    return cues


def edge_ink(img):
    px = img.load()
    w, h = img.size
    bad = 0
    for x in list(range(0, 14)) + list(range(w - 14, w)):
        for y in range(0, h, 2):
            p = px[x, y]
            if all(max(abs(a - b) for a, b in zip(p, bg)) > 40 for bg in BACKGROUNDS):
                bad += 1
    return bad


def visible_texts():
    """(label, text) for everything that can be drawn in a frame."""
    out = []
    for f in sorted(os.listdir(os.path.join(ROOT, "release", "casts"))):
        if f.endswith(".cast"):
            with open(os.path.join(ROOT, "release", "casts", f), encoding="utf-8") as fh:
                fh.readline()
                out.append((f"release/casts/{f}", "".join(json.loads(ln)[2] for ln in fh if ln.strip())))
    for r in vt.timeline():
        out.append((f"caption {r['scene']}", r["caption"]))
    with open(os.path.join(ROOT, "scripts", "render_video.py"), encoding="utf-8") as fh:
        strings = re.findall(r'"([^"\n]*)"', fh.read())
    out.append(("scripts/render_video.py strings", "\n".join(strings)))
    return out


def private_findings(texts):
    user = getpass.getuser()
    host = socket.gethostname()
    bridge = ipaddress.ip_network("192.168.122.0/24")
    found = []
    for label, text in texts:
        t = text
        for a in ALLOWED:
            t = t.replace(a, "")
        if re.search(re.escape(user), t, re.I):
            found.append(f"{label}: the host user name")
        if host and len(host) > 2 and re.search(r"\b" + re.escape(host) + r"\b", t, re.I):
            found.append(f"{label}: the host name")
        if re.search(r"[\w.+-]+@[\w-]+\.[\w.-]+", t):
            found.append(f"{label}: an e-mail address")
        if "/home/" in t:
            found.append(f"{label}: a host path /home/...")
        for m in re.finditer(r"(?<![\d.])(\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3})(?![\d.])", t):
            try:
                ip = ipaddress.ip_address(m.group(1))
            except ValueError:
                continue
            if ip not in bridge:
                found.append(f"{label}: address {ip} outside the test bridge")
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--video", default=os.path.join(ROOT, "release", "tether-demo.mp4"))
    ap.add_argument("--srt", default=os.path.join(ROOT, "release", "captions.srt"))
    ap.add_argument("--frames", default=os.path.join(ROOT, "build", "video", "frames"))
    a = ap.parse_args()
    rows = vt.timeline()
    end = rows[-1]["end"]
    cues = srt_cues(a.srt)
    times = set(float(s) + 0.5 for s in range(end))
    times |= {round(r["start"] + 0.15, 2) for r in rows}
    times |= {round(c0 + 0.15, 2) for c0, _, _ in cues}
    times = sorted(t for t in times if t < end)
    shutil.rmtree(a.frames, ignore_errors=True)
    os.makedirs(a.frames)
    ff = ffmpeg()
    fails = 0
    edge_bad = []
    paths = []
    for t in times:
        p = os.path.join(a.frames, f"t{t:07.2f}.png")
        r = subprocess.run([ff, "-loglevel", "error", "-y", "-ss", f"{t:.2f}", "-i", a.video, "-frames:v", "1", p])
        if r.returncode != 0 or not os.path.isfile(p):
            print(f"FAIL: no frame at {t:.2f} s")
            fails += 1
            continue
        img = Image.open(p).convert("RGB")
        if img.size != (1920, 1080):
            print(f"FAIL: frame at {t:.2f} s is {img.size}")
            fails += 1
        n = edge_ink(img)
        if n:
            edge_bad.append(f"{t:.2f} s ({n} px)")
        paths.append((t, p))
    print(f"frames: {len(paths)} extracted ({end} one per second, plus {len(rows)} scene and {len(cues)} caption changes) -> "
          f"{os.path.relpath(a.frames, ROOT)}")
    if edge_bad:
        print("FAIL: text or lines touch the left or right edge (cut off) at " + ", ".join(edge_bad))
        fails += 1
    else:
        print(f"PASS: no frame has ink within 14 px of the left or right edge ({len(paths)} frames)")
    texts = visible_texts()
    priv = private_findings(texts)
    if priv:
        print("FAIL: private data: " + "; ".join(priv))
        fails += 1
    else:
        print(f"PASS: no user name, host name, e-mail, /home path or address outside 192.168.122.0/24 in any shown text "
              f"({len(texts)} sources: {len(texts) - len(rows) - 1} recordings, {len(rows)} captions, the drawn strings)")
    with open(os.path.join(ROOT, "docs", "CLAIMS_AUDIT.md"), encoding="utf-8") as f:
        audit = f.read()
    missing = [s for _, _, s in cues if s not in audit]
    if missing:
        print("FAIL: caption sentences not listed in docs/CLAIMS_AUDIT.md: " + " | ".join(missing))
        fails += 1
    else:
        print(f"PASS: every caption sentence ({len(cues)}) is listed in docs/CLAIMS_AUDIT.md")
    # Contact sheets for a visual check.
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 22)
    for k in range(0, len(paths), 16):
        sheet = Image.new("RGB", (4 * 480, 4 * 300), (0, 0, 0))
        d = ImageDraw.Draw(sheet)
        for j, (t, p) in enumerate(paths[k:k + 16]):
            x, y = (j % 4) * 480, (j // 4) * 300
            sheet.paste(Image.open(p).convert("RGB").resize((480, 270)), (x, y))
            d.text((x + 6, y + 272), f"{int(t // 60)}:{t % 60:05.2f}", font=font, fill=(255, 255, 255))
        sheet.save(os.path.join(a.frames, f"sheet-{k // 16 + 1:02d}.png"))
    print(f"contact sheets: {(len(paths) + 15) // 16} in {os.path.relpath(a.frames, ROOT)}/sheet-NN.png")
    print(f"frames-check: {'OK' if not fails else f'{fails} failure(s)'}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
