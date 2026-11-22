#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check that the voice-over fits the demo video's timeline and matches its captions (VIDEO.6).

  video_fit.py [--voice build/video/voice] [--srt release/captions.srt]

For each row of docs/DEMO_SCRIPT.md: the slot length and the length of its speech as scripts/render_video.py
places it (first clip 0.4 s into the slot, 0.3 s between clips; the clips made by scripts/voice.py), and
whether it fits (ends at least 0.1 s before the slot does, the renderer's own rule). Then: the sentences in
release/captions.srt are exactly the caption sentences of the script, in order. Exit 1 on any mismatch.
"""
import argparse
import os
import re
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import video_timeline as vt  # noqa: E402
from render_video import VOICE_GAP, VOICE_LEAD  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--voice", default=os.path.join(vt.ROOT, "build", "video", "voice"))
    ap.add_argument("--srt", default=os.path.join(vt.ROOT, "release", "captions.srt"))
    a = ap.parse_args()
    ok = True
    total = 0.0
    rows = vt.timeline()
    for row in rows:
        t = VOICE_LEAD
        for s in row["sentences"]:
            p = os.path.join(a.voice, vt.clip_name(s))
            if not os.path.isfile(p):
                sys.exit(f"video-fit: no clip for '{s[:40]}...'. fix: python3 scripts/voice.py")
            with wave.open(p, "rb") as w:
                n = w.getnframes() / w.getframerate()
            total += n
            t += n + VOICE_GAP
        t -= VOICE_GAP
        slot = row["end"] - row["start"]
        fits = t <= slot - 0.1
        ok = ok and fits
        print(f"{row['scene']:<15} slot {slot:3d} s  speech incl. lead/gaps {t:5.1f} s  fits: {fits}")
    print(f"total speech {total:.1f} s, timeline {rows[-1]['end']} s")
    want = [s for row in rows for s in row["sentences"]]
    with open(a.srt, encoding="utf-8") as f:
        blocks = [b.strip().split("\n", 2) for b in f.read().strip().split("\n\n")]
    got = [re.sub(r"\s+", " ", b[2]).strip() for b in blocks if len(b) == 3]
    same = got == want
    ok = ok and same
    print(f"captions.srt sentences == DEMO_SCRIPT sentences (spoken in this order): {same} {len(want)}")
    if not ok:
        print("video-fit: FAILED. fix: shorten the caption or lengthen the slot in docs/DEMO_SCRIPT.md, "
              "then python3 scripts/voice.py && python3 scripts/render_video.py")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
