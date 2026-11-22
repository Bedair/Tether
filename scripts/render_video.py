#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Render the demo video (docs/PLAN.md M8 and VIDEO.1-7, release/BUILD_VIDEO.md).

  render_video.py [--out release/tether-demo.mp4] [--srt release/captions.srt] [--fps 10]
                  [--voice build/video/voice] [--no-voice] [--preview SLIDE --out FILE.png]

The timeline is the table in docs/DEMO_SCRIPT.md (scripts/video_timeline.py). Each row's scene is one of:
  NN-name       a terminal scene: release/casts/NN-name.cast, recorded from demo/NN-name.sh on the two QEMU
                nodes, played at real speed (pyte terminal emulation); the last frame is held until the slot
                ends. A recording longer than its slot is an error: nothing is sped up or cut.
  opening, architecture, compare
                drawn slides (Pillow shapes and text; no logos, no third-party images)
  chart-latency, chart-priority
                charts drawn from committed evidence files only (paths in CHART_SOURCES); no typed values
  end           the end card, which fills the whole frame
The caption column is also the voice-over. Each sentence is a clip made by scripts/voice.py (Piper, local);
the clips of a slot follow each other from 0.4 s after the slot starts with 0.3 s between them, and a slot
whose speech does not fit is an error. Each sentence is burned in while it is spoken and written to
release/captions.srt with the same times. Frames are piped to ffmpeg (imageio-ffmpeg's binary) as 1920x1080
H.264 with the voice as AAC. No music.
"""
import argparse
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import textwrap
import wave

import pyte
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import video_timeline as vt  # noqa: E402

ROOT = vt.ROOT
W, H = 1920, 1080
COLS, ROWS = 88, 20
TOP, CAP_Y = 52, 878                      # top bar height; caption bar from CAP_Y to the bottom
VOICE_LEAD, VOICE_GAP, RATE = 0.4, 0.3, 22050
FONT_DIR = "/usr/share/fonts/truetype/dejavu/"
MONO, MONO_BOLD = FONT_DIR + "DejaVuSansMono.ttf", FONT_DIR + "DejaVuSansMono-Bold.ttf"
SANS, SANS_BOLD = FONT_DIR + "DejaVuSans.ttf", FONT_DIR + "DejaVuSans-Bold.ttf"
# Dark surface and text tokens; two categorical series checked with the dataviz palette validator
# (dark mode: lightness, chroma, CVD and contrast all pass; docs/DECISIONS.md).
BG, PANEL, FG, DIM, MUTED, GRID = (26, 26, 25), (36, 37, 38), (240, 239, 236), (195, 194, 183), (140, 140, 132), (70, 70, 66)
S1, S2 = (57, 135, 229), (217, 89, 38)    # #3987e5 blue, #d95926 orange
PROMPT = {"node-a$": (126, 211, 120), "node-b$": (110, 190, 235)}
TERM_LABEL = "real run on QNX 8.0: node A and node B (two QEMU nodes)"
CHART_SOURCES = {
    "latency": "evidence/M5.4/bench/summary.txt",
    "cut": "evidence/M5.4/bench/cut-runs.txt",
    "priority": "evidence/AUDIT.2/output.txt",
    "fuzz_proto": "evidence/M2.2/fuzz_proto.log",
    "fuzz_policy": "evidence/M2.2/fuzz_policy.log",
}
SLIDES = {"opening", "architecture", "compare", "chart-latency", "chart-priority", "end"}
TERM = re.compile(r"^\d\d-[a-z0-9-]+$")


def die(msg):
    sys.exit("render: " + msg)


def font(path, size):
    return ImageFont.truetype(path, size)


# ---------------------------------------------------------------- data for the charts (committed files only)

def src(key):
    p = os.path.join(ROOT, CHART_SOURCES[key])
    if not os.path.isfile(p):
        die(f"{CHART_SOURCES[key]} missing. fix: restore it from git")
    with open(p, encoding="utf-8", errors="replace") as f:
        return f.read()


def latency_data():
    out = {}
    for m in re.finditer(r"^(remote A->B|local  on B) lat op=(\w+) n=\d+ p50=(\d+) p99=(\d+)", src("latency"), re.M):
        out.setdefault(m.group(2), {})["remote" if m.group(1).startswith("remote") else "local"] = (int(m.group(3)), int(m.group(4)))
    ops = ["open", "read64", "read4k", "write64", "stat", "devctl"]
    for op in ops:
        if set(out.get(op, {})) != {"remote", "local"}:
            die(f"{CHART_SOURCES['latency']}: no remote and local line for op={op}")
    return [(op, out[op]["remote"][0], out[op]["local"][0]) for op in ops]


def cut_data():
    runs = [(int(m.group(1)), float(m.group(2)), float(m.group(3)))
            for m in re.finditer(r"^run=(\d+) detect_ms=([\d.]+) .* recover_ms=([\d.]+) .*result=ok", src("cut"), re.M)]
    if len(runs) < 10:
        die(f"{CHART_SOURCES['cut']}: {len(runs)} successful runs, expected 10")
    return runs


def priority_data():
    text = src("priority")
    runs = {}
    for m in re.finditer(r"^run(\d+)-([PN])-p(\d+): rtt n=\d+ prio=\d+ p50=(\d+)", text, re.M):
        runs[(int(m.group(1)), m.group(2), int(m.group(3)))] = int(m.group(4))
    idle = re.search(r"^idle-P-p30: rtt n=\d+ prio=30 p50=(\d+)", text, re.M)
    if not runs or not idle:
        die(f"{CHART_SOURCES['priority']}: no per-run or idle lines")
    res = {}
    for mode in "PN":
        for prio in (30, 10):
            v = [p50 for (r, md, pr), p50 in runs.items() if md == mode and pr == prio]
            if len(v) != 5:
                die(f"{CHART_SOURCES['priority']}: {len(v)} runs for mode {mode} prio {prio}, expected 5")
            res[(mode, prio)] = (statistics.median(v), min(v), max(v))
    # Cross-check with the summary the test itself printed.
    for mode, word in (("P", "with"), ("N", "without")):
        for prio in (30, 10):
            m = re.search(rf"^prio {prio} {word} propagation .*p50 median=(\d+) min=(\d+) max=(\d+)", text, re.M)
            if not m or tuple(int(x) for x in m.groups()) != tuple(int(x) for x in res[(mode, prio)]):
                die(f"{CHART_SOURCES['priority']}: computed medians differ from the summary line for {word} propagation, prio {prio}")
    return res, int(idle.group(1))


def fuzz_data(key):
    text = src(key)
    m = re.findall(r"Done (\d+) runs in (\d+) second", text)
    if not m:
        die(f"{CHART_SOURCES[key]}: no 'Done N runs' line (the campaign did not finish)")
    crashes = len(re.findall(r"Test unit written to|ERROR: libFuzzer|SUMMARY: \w+Sanitizer", text))
    return int(m[-1][0]), int(m[-1][1]), crashes


# ---------------------------------------------------------------- drawing

class Painter:
    def __init__(self):
        self.mono, self.mono_b = font(MONO, 34), font(MONO_BOLD, 34)
        self.cap = font(SANS, 40)
        self.bar = font(SANS, 25)
        self.f = {s: font(SANS, s) for s in (24, 26, 28, 30, 32, 34, 38, 44, 52)}
        self.b = {s: font(SANS_BOLD, s) for s in (28, 32, 36, 40, 48, 64, 120)}
        self.cw = self.mono.getlength("M")
        self.lh = 40
        self.x0 = int((W - self.cw * COLS) / 2)
        self.y0 = TOP + 14

    # common frame parts
    def chrome(self, d, left, caption):
        d.rectangle([0, 0, W, TOP], fill=PANEL)
        d.text((40, 12), left, font=self.bar, fill=DIM)
        d.text((W - 40 - d.textlength("Tether", font=self.bar), 12), "Tether", font=self.bar, fill=DIM)
        d.rectangle([0, CAP_Y, W, H], fill=PANEL)
        lines = textwrap.wrap(caption or "", width=74)[:4]
        y = CAP_Y + (H - CAP_Y - len(lines) * 50) // 2
        for ln in lines:
            d.text(((W - d.textlength(ln, font=self.cap)) / 2, y), ln, font=self.cap, fill=FG)
            y += 50

    def center(self, d, y, text, f, fill=FG, cx=W / 2):
        d.text((cx - d.textlength(text, font=f) / 2, y), text, font=f, fill=fill)

    def box(self, d, xy, title, lines=(), accent=S1, title_font=None, line_font=None):
        x1, y1, x2, y2 = xy
        d.rounded_rectangle(xy, radius=14, fill=PANEL, outline=accent, width=3)
        tf, lf = title_font or self.b[32], line_font or self.f[28]
        self.center(d, y1 + 16, title, tf, FG, (x1 + x2) / 2)
        y = y1 + 16 + tf.size + 12
        for ln in lines:
            self.center(d, y, ln, lf, DIM, (x1 + x2) / 2)
            y += lf.size + 8

    def arrow(self, d, a, b, color=DIM, width=4, label=None, lf=None):
        (x1, y1), (x2, y2) = a, b
        d.line([a, b], fill=color, width=width)
        import math
        ang = math.atan2(y2 - y1, x2 - x1)
        for s in (+1, -1):
            d.line([b, (x2 - 22 * math.cos(ang + s * 0.45), y2 - 22 * math.sin(ang + s * 0.45))], fill=color, width=width)
        if label:
            lf = lf or self.f[26]
            d.text(((x1 + x2) / 2 + 16, (y1 + y2) / 2 - lf.size / 2), label, font=lf, fill=MUTED)

    # terminal scenes
    def terminal(self, screen, caption):
        img = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(img)
        self.chrome(d, TERM_LABEL, caption)
        for r in range(ROWS):
            text = "".join(screen.buffer[r][c].data for c in range(COLS)).rstrip()
            if not text:
                continue
            color, f = FG, self.mono
            for p, col in PROMPT.items():
                if text.startswith(p):
                    color, f = col, self.mono_b
            if text.startswith("(exit status"):
                color = (230, 120, 110)
            d.text((self.x0, self.y0 + r * self.lh), text, font=f, fill=color)
        return img

    # slides
    def slide(self, name, caption):
        if name == "end":
            return self.end_card()
        img = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(img)
        label = {"opening": "drawn sketch; sources in docs/SOURCES.md",
                 "architecture": "architecture (drawn diagram)",
                 "compare": "Qnet vs Tether (docs/THREAT_MODEL.md)",
                 "chart-latency": "charts from committed QNX 8.0 runs on QEMU (not representative)",
                 "chart-priority": "charts from committed QNX 8.0 runs on QEMU (not representative)"}[name]
        self.chrome(d, label, caption)
        getattr(self, "draw_" + name.replace("-", "_"))(d)
        return img

    def draw_opening(self, d):
        # A robot sketch with two boards on one Ethernet link.
        ox, oy = 150, 170
        d.rounded_rectangle([ox + 140, oy, ox + 560, oy + 150], radius=30, outline=DIM, width=5)       # head
        for ex in (ox + 260, ox + 440):
            d.ellipse([ex - 22, oy + 52, ex + 22, oy + 96], outline=DIM, width=5)
        d.line([(ox + 350, oy - 40), (ox + 350, oy)], fill=DIM, width=5)
        d.ellipse([ox + 336, oy - 62, ox + 364, oy - 34], outline=DIM, width=5)
        d.rounded_rectangle([ox, oy + 180, ox + 700, oy + 560], radius=36, outline=DIM, width=5)      # body
        for wx in (ox + 130, ox + 570):
            d.ellipse([wx - 70, oy + 540, wx + 70, oy + 680], outline=DIM, width=5)
        self.box(d, (ox + 40, oy + 230, ox + 320, oy + 420), "compute", ["board", "QNX"], S1)
        self.box(d, (ox + 380, oy + 230, ox + 660, oy + 420), "sensor", ["board", "QNX"], S2)
        d.line([(ox + 320, oy + 325), (ox + 380, oy + 325)], fill=FG, width=6)
        self.center(d, oy + 450, "one Ethernet link", self.f[28], DIM, ox + 350)
        tx = 1000
        d.text((tx, 200), "QNX 8.0 removed Qnet.", font=self.b[64], fill=FG)
        y = 320
        for ln in ["Qnet: a program on one QNX node used",
                   "another node's devices as if local,",
                   "through /net/<node>/dev/...",
                   "",
                   "Documented weaknesses: no authentication",
                   "beyond the sender's user ID, broadcast",
                   "discovery, failures that could block."]:
            d.text((tx, y), ln, font=self.f[38], fill=DIM if ln.startswith(("Qnet", "another", "through")) else FG)
            y += 54
        d.text((tx, 790), "Sources: QNX 8.0 discontinuation notice, QNX Qnet security docs", font=self.f[24], fill=MUTED)
        d.text((tx, 822), "(URLs in docs/SOURCES.md)", font=self.f[24], fill=MUTED)

    def draw_architecture(self, d):
        self.center(d, 80, "node A (client side)", self.b[36], S1, 480)
        self.center(d, 80, "node B (exporting side)", self.b[36], S2, 1440)
        lf = self.f[28]
        self.box(d, (160, 150, 800, 290), "unchanged app", ["open / read / devctl on", "/net/qnxqemu-b/dev/demo_sensor"], S1, line_font=lf)
        self.arrow(d, (480, 290), (480, 360))
        self.box(d, (160, 360, 800, 540), "tetherd proxy", ["QNX resource manager at /net/qnxqemu-b",
                                                           "deferred replies, deadline per request"], S1, line_font=lf)
        self.box(d, (1120, 150, 1760, 330), "tetherd exporter", ["policy check: path, operation,", "devctl allowlist, peer"], S2, line_font=lf)
        self.arrow(d, (1440, 330), (1440, 390))
        self.box(d, (1120, 390, 1760, 560), "worker process", ["as the mapped unprivileged user", "(tether_a); root never forwarded"], S2, line_font=lf)
        self.arrow(d, (1440, 560), (1440, 620))
        self.box(d, (1120, 620, 1760, 760), "device", ["/dev/demo_sensor", "B's own permission checks apply"], S2, line_font=lf)
        # The link.
        d.line([(800, 450), (1120, 240)], fill=FG, width=5)
        for x, y in ((1120, 240),):
            d.polygon([(x, y), (x - 30, y + 2), (x - 14, y + 24)], fill=FG)
        self.center(d, 470, "TLS 1.3 link", self.b[32], FG, 960)
        self.center(d, 512, "mutual", self.f[28], DIM, 960)
        self.center(d, 548, "authentication,", self.f[28], DIM, 960)
        self.center(d, 584, "pinned certificates", self.f[28], DIM, 960)
        self.center(d, 800, "Pure user space: ordinary sockets, no kernel changes, no network-stack modules.", self.f[30], MUTED)

    def draw_compare(self, d):
        rows = [("", "Qnet", "Tether"),
                ("Authentication", "sender's user ID only;\nno integrity check", "TLS 1.3, mutual certificates,\npinned per peer"),
                ("Permissions", "claimed user IDs trusted", "exporter decides: allowlists,\nmapped unprivileged user"),
                ("Failures", "could block; connect to a\ndead node succeeded", "deadline on every request;\nETIMEDOUT, EHOSTDOWN, ENOTCONN"),
                ("Discovery", "broadcast advertises\nevery node", "static peers, no broadcast"),
                ("Kernel coupling", "inside io-pkt and kernel\nmessage passing", "user-space process over\nordinary sockets")]
        xs = (120, 520, 1120)
        y = 80
        for i, row in enumerate(rows):
            h = 74 if i == 0 else 128
            if i:
                d.line([(120, y), (1800, y)], fill=GRID, width=2)
            for j, cell in enumerate(row):
                if i == 0:
                    f, col = self.b[40], (S2 if j == 1 else S1 if j == 2 else FG)
                elif j == 0:
                    f, col = self.b[32], FG
                else:
                    f, col = self.f[32], (DIM if j == 1 else FG)
                yy = y + 14
                for ln in cell.split("\n"):
                    d.text((xs[j], yy), ln, font=f, fill=col)
                    yy += f.size + 10
            y += h
        d.text((120, y + 14), "Qnet column: documented weaknesses (docs/THREAT_MODEL.md, docs/SOURCES.md). Codelab: docs/CODELAB.md",
               font=self.f[24], fill=MUTED)

    # charts
    def axes_note(self, d, x, y, text):
        d.text((x, y), text, font=self.f[24], fill=MUTED)

    def legend(self, d, x, y, items):
        for col, name in items:
            d.rounded_rectangle([x, y + 6, x + 26, y + 32], radius=4, fill=col)
            d.text((x + 38, y), name, font=self.f[28], fill=DIM)
            x += 38 + d.textlength(name, font=self.f[28]) + 40

    def draw_chart_latency(self, d):
        import math
        data = latency_data()
        # Left: round-trip p50 per operation, remote vs local, log scale.
        x0, x1, top = 260, 900, 150
        d.text((80, 74), "Round trip, p50, per operation (log scale)", font=self.b[32], fill=FG)
        self.legend(d, 80, 112, [(S1, "remote A -> B"), (S2, "local on B")])
        lo, hi = 1, 20000
        sx = lambda v: x0 + (math.log10(max(v, lo)) - math.log10(lo)) / (math.log10(hi) - math.log10(lo)) * (x1 - x0)
        for v, lab in ((1, "1 us"), (10, "10 us"), (100, "100 us"), (1000, "1 ms"), (10000, "10 ms")):
            d.line([(sx(v), top + 20), (sx(v), 780)], fill=GRID, width=1)
            self.center(d, 786, lab, self.f[24], MUTED, sx(v))
        names = {"open": "open", "read64": "read 64 B", "read4k": "read 4 KiB", "write64": "write 64 B", "stat": "stat", "devctl": "devctl"}
        y = top + 34
        for op, remote, local in data:
            d.text((80, y + 14), names[op], font=self.f[28], fill=DIM)
            for v, col, dy in ((remote, S1, 0), (local, S2, 40)):
                d.rounded_rectangle([x0, y + dy, max(sx(v), x0 + 8), y + dy + 34], radius=4, fill=col)
                lab = f"{v / 1000:.1f} ms" if v >= 1000 else f"{v} us"
                d.text((max(sx(v), x0 + 8) + 10, y + dy + 2), lab, font=self.f[24], fill=FG)
            y += 100
        self.axes_note(d, 80, 826, "source: " + CHART_SOURCES["latency"] + " (1000 requests per operation)")
        # Right: link-cut detection and recovery, 10 runs.
        runs = cut_data()
        px0, px1, py0, py1 = 1130, 1820, 200, 760
        d.text((1040, 74), "Silent link cut, 10 runs", font=self.b[32], fill=FG)
        self.legend(d, 1040, 112, [(S1, "declared down"), (S2, "first request after it returns")])
        vmax = 800
        sy = lambda v: py1 - v / vmax * (py1 - py0)
        for v in (0, 200, 400, 600, 800):
            d.line([(px0, sy(v)), (px1, sy(v))], fill=GRID, width=1)
            d.text((px0 - 16 - d.textlength(f"{v} ms", font=self.f[24]), sy(v) - 14), f"{v} ms", font=self.f[24], fill=MUTED)
        step = (px1 - px0) / len(runs)
        for i, (n, det, rec) in enumerate(runs):
            cx = px0 + step * (i + 0.5)
            for v, col in ((det, S1), (rec, S2)):
                d.ellipse([cx - 11, sy(v) - 11, cx + 11, sy(v) + 11], fill=col, outline=BG, width=2)
            self.center(d, py1 + 8, str(n), self.f[24], MUTED, cx)
        dets, recs = [r[1] for r in runs], [r[2] for r in runs]
        d.text((px0 + 10, sy(max(dets)) - 50), f"{min(dets):.0f}-{max(dets):.0f} ms", font=self.f[28], fill=FG)
        d.text((px0 + 10, sy(min(recs)) + 18), f"{min(recs):.0f}-{max(recs):.0f} ms", font=self.f[28], fill=FG)
        self.center(d, py1 + 40, "run", self.f[24], MUTED, (px0 + px1) / 2)
        self.axes_note(d, 1040, 826, "source: " + CHART_SOURCES["cut"] + " (heartbeat 200 ms)")

    def draw_chart_priority(self, d):
        res, idle = priority_data()
        x0, x1, py0, py1 = 200, 860, 200, 740
        d.text((80, 74), "Remote read p50 under the same load (5 runs each)", font=self.b[32], fill=FG)
        self.legend(d, 80, 112, [(S1, "high priority (30)"), (S2, "low priority (10)")])
        vmax = 25000
        sy = lambda v: py1 - v / vmax * (py1 - py0)
        for v in (0, 5000, 10000, 15000, 20000, 25000):
            d.line([(x0, sy(v)), (x1, sy(v))], fill=GRID, width=1)
            d.text((x0 - 16 - d.textlength(f"{v // 1000} ms", font=self.f[24]), sy(v) - 14), f"{v // 1000} ms", font=self.f[24], fill=MUTED)
        groups = [("P", "with propagation"), ("N", "without propagation")]
        gw = (x1 - x0) / 2
        for gi, (mode, name) in enumerate(groups):
            gx = x0 + gw * gi + gw / 2
            for k, (prio, col) in enumerate(((30, S1), (10, S2))):
                med, mn, mx = res[(mode, prio)]
                bx = gx - 110 + k * 120
                d.rounded_rectangle([bx, sy(med), bx + 100, py1], radius=4, fill=col)
                d.line([(bx + 50, sy(mn)), (bx + 50, sy(mx))], fill=FG, width=3)
                for v in (mn, mx):
                    d.line([(bx + 36, sy(v)), (bx + 64, sy(v))], fill=FG, width=3)
                self.center(d, py1 - 44, f"{med / 1000:.1f}", self.b[28], FG, bx + 50)
            self.center(d, py1 + 12, name, self.f[28], DIM, gx)
        for xx in range(int(x0), int(x1), 24):   # dashed reference line
            d.line([(xx, sy(idle)), (min(xx + 14, x1), sy(idle))], fill=FG, width=2)
        d.text((x1 + 12, sy(idle) - 48), "unloaded,", font=self.f[24], fill=FG)
        d.text((x1 + 12, sy(idle) - 20), "high prio:", font=self.f[24], fill=FG)
        d.text((x1 + 12, sy(idle) + 8), f"{idle / 1000:.1f} ms", font=self.f[24], fill=FG)
        self.axes_note(d, 80, 800, "bars: median of the 5 run p50s (value in ms); whiskers: min-max")
        self.axes_note(d, 80, 830, "source: " + CHART_SOURCES["priority"])
        # Right: fuzzing totals as stat tiles.
        d.text((1080, 74), "Decoder fuzzing (libFuzzer, host)", font=self.b[32], fill=FG)
        y = 160
        for key, name in (("fuzz_proto", "protocol decoder"), ("fuzz_policy", "policy parser")):
            n, secs, crashes = fuzz_data(key)
            d.rounded_rectangle([1080, y, 1820, y + 280], radius=16, fill=PANEL)
            d.text((1110, y + 20), name, font=self.f[30], fill=DIM)
            d.text((1110, y + 66), f"{n:,} inputs", font=self.b[48], fill=FG)
            d.text((1110, y + 140), f"in {secs} s ({secs / 60:.0f} min)", font=self.f[34], fill=DIM)
            d.text((1110, y + 196), f"{crashes} crashes", font=self.b[40], fill=FG)
            y += 310
        self.axes_note(d, 1080, 800, "sources: " + CHART_SOURCES["fuzz_proto"] + ",")
        self.axes_note(d, 1080, 830, CHART_SOURCES["fuzz_policy"])

    def end_card(self):
        img = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(img)
        self.center(d, 250, "Tether", self.b[120])
        self.center(d, 430, "Qnet's idea, done safely, for QNX 8.0", self.f[52])
        self.center(d, 540, "github.com/Bedair/Tether", self.b[48], S1)
        self.center(d, 630, "Apache-2.0   ·   codelab: docs/CODELAB.md", self.f[38], DIM)
        self.center(d, 760, "Terminal scenes: real runs on two QEMU nodes with QNX 8.0. Numbers: QEMU, not representative.", self.f[28], MUTED)
        return img


# ---------------------------------------------------------------- timeline, voice, encode

def load_cast(name):
    p = os.path.join(ROOT, "release", "casts", f"{name}.cast")
    if not os.path.isfile(p):
        die(f"{os.path.relpath(p, ROOT)} missing. fix: record it with demo/record.sh {name}")
    with open(p, encoding="utf-8") as f:
        head = json.loads(f.readline())
        ev = [json.loads(ln) for ln in f if ln.strip()]
    if head.get("width") != COLS or head.get("height") != ROWS:
        die(f"{p} is {head.get('width')}x{head.get('height')}, expected {COLS}x{ROWS}. fix: re-record with demo/record.sh")
    return [(t, d) for t, k, d in ev if k == "o"]


def clip(voice_dir, sentence):
    p = os.path.join(voice_dir, vt.clip_name(sentence))
    if not os.path.isfile(p):
        die(f"no voice clip for \"{sentence[:50]}...\". fix: python3 scripts/voice.py")
    with wave.open(p, "rb") as w:
        if w.getframerate() != RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
            die(f"{p}: expected 16-bit mono {RATE} Hz")
        return w.readframes(w.getnframes())


def place_voice(rows, voice_dir):
    """Caption intervals per sentence and the voice track (bytes) for the whole timeline."""
    cues, track = [], bytearray(2 * RATE * rows[-1]["end"])
    for row in rows:
        t = row["start"] + VOICE_LEAD
        starts = []
        for s in row["sentences"]:
            pcm = clip(voice_dir, s) if voice_dir else b"\0\0" * int(RATE * 0.1)
            off = int(t * RATE) * 2
            track[off:off + len(pcm)] = pcm
            starts.append(t)
            t += len(pcm) / 2 / RATE + VOICE_GAP
        if voice_dir and t - VOICE_GAP > row["end"] - 0.1:
            die(f"the speech of scene {row['scene']} takes {t - VOICE_GAP - row['start']:.1f} s, its slot is "
                f"{row['end'] - row['start']} s. fix: shorten its caption or lengthen its slot in docs/DEMO_SCRIPT.md")
        for i, s in enumerate(row["sentences"]):
            a = row["start"] if i == 0 else starts[i]
            b = starts[i + 1] if i + 1 < len(starts) else row["end"]
            cues.append((a, b, s))
    return cues, bytes(track[:2 * RATE * rows[-1]["end"]])


def srt_time(s):
    ms = int(round(s * 1000))
    return f"{ms // 3600000:02d}:{ms % 3600000 // 60000:02d}:{ms % 60000 // 1000:02d},{ms % 1000:03d}"


def ffmpeg_exe():
    try:
        import imageio_ffmpeg
        return imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        exe = shutil.which("ffmpeg")
        if exe is None:
            die("no ffmpeg. fix: pip install --user imageio-ffmpeg")
        return exe


def check_rows(rows):
    end = 0
    for row in rows:
        if row["start"] != end:
            die(f"timeline row {row['scene']} starts at {row['start']} s, the previous one ended at {end} s")
        end = row["end"]
        n = row["scene"]
        if n not in SLIDES and not TERM.match(n):
            die(f"unknown scene '{n}' in docs/DEMO_SCRIPT.md. fix: use NN-name (a demo/ script) or one of {sorted(SLIDES)}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "release", "tether-demo.mp4"))
    ap.add_argument("--srt", default=os.path.join(ROOT, "release", "captions.srt"))
    ap.add_argument("--fps", type=int, default=10)
    ap.add_argument("--voice", default=os.path.join(ROOT, "build", "video", "voice"))
    ap.add_argument("--no-voice", action="store_true", help="silent video (tests only)")
    ap.add_argument("--timeline", default=None, help="another DEMO_SCRIPT.md (tests only)")
    ap.add_argument("--preview", default=None, help="write one slide (with its first caption) to --out as PNG")
    a = ap.parse_args()
    if a.preview:
        row = next((r for r in vt.timeline(a.timeline) if r["scene"] == a.preview), None)
        if a.preview not in SLIDES or row is None:
            die(f"--preview: no slide {a.preview} in the timeline")
        Painter().slide(a.preview, row["sentences"][0]).save(a.out)
        return 0
    rows = vt.timeline(a.timeline)
    check_rows(rows)
    paint = Painter()
    casts = {}
    for row in rows:
        if TERM.match(row["scene"]):
            ev = load_cast(row["scene"])
            length = ev[-1][0] if ev else 0.0
            slot = row["end"] - row["start"]
            if length > slot:
                die(f"scene {row['scene']} recording is {length:.1f} s, its slot is {slot} s. fix: re-record it with a smaller pause (demo/record.sh)")
            casts[row["scene"]] = ev
            print(f"render: scene {row['scene']}: recording {length:.1f} s in a {slot} s slot")
    cues, track = place_voice(rows, None if a.no_voice else a.voice)
    total = rows[-1]["end"]
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    wav = a.out + ".voice.wav"
    with wave.open(wav, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(track)
    cmd = [ffmpeg_exe(), "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
           "-r", str(a.fps), "-i", "-", "-i", wav, "-map", "0:v", "-map", "1:a", "-c:v", "libx264", "-preset", "medium",
           "-crf", "22", "-tune", "stillimage", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "64k", "-ac", "1",
           "-t", str(total), "-movflags", "+faststart", a.out]
    enc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    caption_at = lambda t: next((s for (c0, c1, s) in cues if c0 <= t < c1), "")
    frames = 0
    try:
        for row in rows:
            n = row["scene"]
            ev = casts.get(n)
            screen = stream = None
            if ev is not None:
                screen = pyte.Screen(COLS, ROWS)
                stream = pyte.ByteStream(screen)
            i, raw, key = 0, None, None
            for k in range((row["end"] - row["start"]) * a.fps):
                t = row["start"] + k / a.fps
                cap = caption_at(t)
                dirty = False
                while ev is not None and i < len(ev) and ev[i][0] <= t - row["start"]:
                    stream.feed(ev[i][1].encode("utf-8"))
                    i += 1
                    dirty = True
                if dirty or cap != key or raw is None:
                    img = paint.terminal(screen, cap) if ev is not None else paint.slide(n, cap)
                    raw, key = img.tobytes(), cap
                enc.stdin.write(raw)
                frames += 1
    finally:
        enc.stdin.close()
        rc = enc.wait()
        os.unlink(wav)
    if rc != 0:
        die("ffmpeg failed")
    with open(a.srt, "w", encoding="utf-8") as f:
        for k, (c0, c1, s) in enumerate(cues, 1):
            f.write(f"{k}\n{srt_time(c0)} --> {srt_time(c1)}\n{s}\n\n")
    print(f"render: {frames} frames at {a.fps} fps = {frames / a.fps:.1f} s, {len(cues)} captions, "
          f"voice {'off' if a.no_voice else 'on'} -> {os.path.relpath(a.out, ROOT)}; captions -> {os.path.relpath(a.srt, ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
