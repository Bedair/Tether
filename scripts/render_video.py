#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Render the demo video from real asciinema recordings (docs/PLAN.md M8, release/BUILD_VIDEO.md).

  render_video.py [--out release/tether-demo.mp4] [--srt release/captions.srt] [--fps 10]

The timeline, the scene of each slot and the caption burned into it come from the table in
docs/DEMO_SCRIPT.md ("| m:ss-m:ss | scene | show | caption |"). A scene slot plays
release/casts/scene<N>.cast at real speed (terminal output emulated with pyte) and holds the last frame
until the slot ends; a recording longer than its slot is an error (re-record with a smaller DEMO_PAUSE),
so nothing is sped up or cut. "card" slots are plain text frames. Frames are drawn with Pillow and piped
to ffmpeg (imageio-ffmpeg's binary, or ffmpeg on PATH) as 1920x1080 H.264. No logos, no music.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import textwrap

import pyte
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H = 1920, 1080
COLS, ROWS = 120, 30
MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
MONO_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"
SANS = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
SANS_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
BG, FG, BAR, DIM = (24, 26, 30), (222, 226, 230), (40, 44, 52), (150, 156, 166)
PROMPT = {"node-a$": (126, 211, 120), "node-b$": (110, 190, 235), "node-host$": (236, 200, 110)}
END_CARD = ["Tether", "Qnet's idea, done safely, for QNX 8.0", "github.com/Bedair/Tether", "Apache-2.0"]
ROW = re.compile(r"^\|\s*(\d+):(\d\d)-(\d+):(\d\d)\s*\|\s*([^|]+?)\s*\|\s*([^|]*?)\s*\|\s*(.*?)\s*\|\s*$")


def timeline():
    rows = []
    with open(os.path.join(ROOT, "docs", "DEMO_SCRIPT.md"), encoding="utf-8") as f:
        for ln in f:
            m = ROW.match(ln.rstrip("\n"))
            if m:
                a = int(m.group(1)) * 60 + int(m.group(2))
                b = int(m.group(3)) * 60 + int(m.group(4))
                cap = m.group(7).strip().strip('"')
                rows.append({"start": a, "end": b, "scene": m.group(5), "show": m.group(6), "caption": cap})
    if not rows:
        sys.exit("render: no timeline rows in docs/DEMO_SCRIPT.md. fix: restore the table")
    return rows


def load_cast(n):
    p = os.path.join(ROOT, "release", "casts", f"scene{n}.cast")
    if not os.path.isfile(p):
        sys.exit(f"render: {p} missing. fix: record it (release/BUILD_VIDEO.md)")
    with open(p, encoding="utf-8") as f:
        head = json.loads(f.readline())
        ev = [json.loads(ln) for ln in f if ln.strip()]
    if head.get("width") != COLS or head.get("height") != ROWS:
        sys.exit(f"render: {p} is {head.get('width')}x{head.get('height')}, expected {COLS}x{ROWS}. fix: re-record with --cols {COLS} --rows {ROWS}")
    return [(t, d) for t, k, d in ev if k == "o"]


class Painter:
    def __init__(self):
        self.mono = ImageFont.truetype(MONO, 25)
        self.mono_b = ImageFont.truetype(MONO_BOLD, 25)
        self.cap = ImageFont.truetype(SANS, 36)
        self.bar = ImageFont.truetype(SANS, 26)
        self.big = ImageFont.truetype(SANS_BOLD, 76)
        self.mid = ImageFont.truetype(SANS, 46)
        self.cw = self.mono.getlength("M")
        self.lh = 30
        self.x0 = int((W - self.cw * COLS) / 2)
        self.y0 = 80

    def chrome(self, d, title, caption, right="real run on QNX 8.0 (two QEMU nodes)"):
        d.rectangle([0, 0, W, 56], fill=BAR)
        d.text((self.x0, 14), title, font=self.bar, fill=DIM)
        d.text((W - self.x0 - d.textlength(right, font=self.bar), 14), right, font=self.bar, fill=DIM)
        d.rectangle([0, H - 170, W, H], fill=BAR)
        lines = textwrap.wrap(caption, width=86)[:3]
        y = H - 170 + (170 - len(lines) * 46) // 2
        for ln in lines:
            d.text(((W - d.textlength(ln, font=self.cap)) / 2, y), ln, font=self.cap, fill=FG)
            y += 46

    def terminal(self, screen, title, caption, right):
        img = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(img)
        self.chrome(d, title, caption, right)
        for r in range(ROWS):
            text = "".join(screen.buffer[r][c].data for c in range(COLS)).rstrip()
            if not text:
                continue
            color, font = FG, self.mono
            for p, col in PROMPT.items():
                if text.startswith(p):
                    color, font = col, self.mono_b
            if text.startswith("=== "):
                color, font = (236, 236, 236), self.mono_b
            if text.startswith("(exit status"):
                color = (230, 120, 110)
            d.text((self.x0, self.y0 + r * self.lh), text, font=font, fill=color)
        return img

    def card(self, lines, caption):
        img = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(img)
        self.chrome(d, "Tether", caption, right="title card")
        fonts = [self.big] + [self.mid] * (len(lines) - 1)
        total = sum(f.size + 34 for f in fonts)
        y = (H - 170 - total) // 2 + 28
        for ln, f in zip(lines, fonts):
            d.text(((W - d.textlength(ln, font=f)) / 2, y), ln, font=f, fill=FG)
            y += f.size + 34
        return img


def where(ev):
    """Header label: a scene with no command on a node only shows committed evidence on the host."""
    text = "".join(d for _, d in ev)
    if "node-a$" in text or "node-b$" in text:
        return "real run on QNX 8.0 (two QEMU nodes)"
    return "committed results of QNX 8.0 runs, shown on the host"


def ffmpeg_exe():
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        exe = shutil.which("ffmpeg")
        if exe is None:
            sys.exit("render: no ffmpeg. fix: pip install --user imageio-ffmpeg")
        return exe


def srt_time(s):
    return f"{s // 3600:02d}:{s % 3600 // 60:02d}:{s % 60:02d},000"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "release", "tether-demo.mp4"))
    ap.add_argument("--srt", default=os.path.join(ROOT, "release", "captions.srt"))
    ap.add_argument("--fps", type=int, default=10)
    a = ap.parse_args()
    rows = timeline()
    paint = Painter()
    plan = []
    for row in rows:
        n = row["scene"]
        if n == "card":
            m = re.search(r'"([^"]+)"', row["show"])
            lines = [m.group(1)] if m and row is rows[0] else END_CARD
            plan.append((row, None, lines))
            continue
        ev = load_cast(n)
        length = ev[-1][0] if ev else 0.0
        slot = row["end"] - row["start"]
        if length > slot:
            sys.exit(f"render: scene {n} recording is {length:.1f} s, its slot is {slot} s. fix: re-record it with a smaller DEMO_PAUSE")
        plan.append((row, ev, None))
        print(f"render: scene {n}: recording {length:.1f} s in a {slot} s slot (last frame held {slot - length:.1f} s)")
    cmd = [ffmpeg_exe(), "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
           "-r", str(a.fps), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "20",
           "-pix_fmt", "yuv420p", "-movflags", "+faststart", a.out]
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    enc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    frames = 0
    for row, ev, lines in plan:
        nframes = (row["end"] - row["start"]) * a.fps
        if ev is None:
            raw = paint.card(lines, row["caption"]).tobytes()
            for _ in range(nframes):
                enc.stdin.write(raw)
            frames += nframes
            continue
        screen = pyte.Screen(COLS, ROWS)
        stream = pyte.ByteStream(screen)
        title = f"scene {row['scene']} of {sum(1 for r in rows if r['scene'] != 'card')}"
        right = where(ev)
        i, raw, dirty = 0, None, True
        for k in range(nframes):
            t = k / a.fps
            while i < len(ev) and ev[i][0] <= t:
                stream.feed(ev[i][1].encode("utf-8"))
                i += 1
                dirty = True
            if dirty:
                raw = paint.terminal(screen, title, row["caption"], right).tobytes()
                dirty = False
            enc.stdin.write(raw)
        frames += nframes
    enc.stdin.close()
    if enc.wait() != 0:
        sys.exit("render: ffmpeg failed")
    with open(a.srt, "w", encoding="utf-8") as f:
        for k, row in enumerate(rows, 1):
            f.write(f"{k}\n{srt_time(row['start'])} --> {srt_time(row['end'])}\n{row['caption']}\n\n")
    print(f"render: {frames} frames at {a.fps} fps = {frames / a.fps:.1f} s -> {os.path.relpath(a.out, ROOT)}; captions -> {os.path.relpath(a.srt, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
