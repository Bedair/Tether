#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/render_video.py: the committed recordings (release/casts/) render to a 1920x1080
# H.264 video of exactly the timeline in docs/DEMO_SCRIPT.md (2:45), with one caption per row, and a
# recording longer than its slot is refused instead of being sped up.
set -u
cd "$(dirname "$0")/../.." || exit 1
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 -c 'import pyte, PIL, imageio_ffmpeg' 2>/dev/null || {
    echo "FAIL: render needs pyte, Pillow and imageio-ffmpeg. fix: pip install --user pyte pillow imageio-ffmpeg"; exit 1; }
FF=$(python3 -c 'import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())')

if python3 scripts/render_video.py --out "$tmp/v.mp4" --srt "$tmp/c.srt" > "$tmp/log" 2>&1; then ok "renders ($(tail -1 "$tmp/log"))"; else no "render failed: $(tail -3 "$tmp/log")"; fi
info=$("$FF" -hide_banner -i "$tmp/v.mp4" 2>&1)
grep -q 'Duration: 00:02:45.00' <<< "$info"; [ $? = 0 ] && ok "duration 2:45.00" || no "duration: $(grep Duration <<< "$info")"
grep -qE 'Video: h264 .* 1920x1080' <<< "$info"; [ $? = 0 ] && ok "H.264 1920x1080" || no "stream: $(grep Stream <<< "$info")"
rows=$(grep -cE '^\| [0-9]+:[0-9]{2}-[0-9]+:[0-9]{2} \|' docs/DEMO_SCRIPT.md)
[ "$(grep -c -- ' --> ' "$tmp/c.srt")" = "$rows" ] && ok "one caption per timeline row ($rows)" || no "captions: $(grep -c -- ' --> ' "$tmp/c.srt") for $rows rows"
grep -q '^00:02:40,000 --> 00:02:45,000$' "$tmp/c.srt" && ok "the last caption ends at 2:45" || no "last caption timing"

# A recording longer than its slot is refused.
mkdir -p "$tmp/r/release/casts" "$tmp/r/docs" "$tmp/r/scripts"
cp scripts/render_video.py "$tmp/r/scripts/"
printf '| Time | Scene | Show | Caption |\n|---|---|---|---|\n| 0:00-0:02 | 1 | t | c |\n' > "$tmp/r/docs/DEMO_SCRIPT.md"
printf '{"version": 2, "width": 120, "height": 30}\n[0.1, "o", "a"]\n[5.0, "o", "b"]\n' > "$tmp/r/release/casts/scene1.cast"
if o=$(python3 "$tmp/r/scripts/render_video.py" --out "$tmp/r/x.mp4" --srt "$tmp/r/x.srt" 2>&1); then no "a 5 s recording in a 2 s slot is accepted"
elif grep -q 'recording is 5.0 s, its slot is 2 s' <<< "$o"; then ok "a recording longer than its slot is refused"
else no "unexpected message: $o"; fi

# The header says "real run on QNX" only for scenes with a command on a node.
lab=$(cd scripts && python3 -B -c 'import render_video as r
print(r.where([(0, "node-a$ ls")])); print(r.where([(0, "node-host$ grep x")]))')
[ "$(sed -n 1p <<< "$lab")" = "real run on QNX 8.0 (two QEMU nodes)" ] && ok "node scene labelled as a QNX run" || no "node label: $lab"
grep -q '^committed results of QNX 8.0 runs, shown on the host$' <<< "$lab" && ok "host-only scene labelled as committed results" || no "host label: $lab"

echo "render-video: $pass passed, $fail failed"
[ "$fail" = 0 ]
