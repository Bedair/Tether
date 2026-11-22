#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of the video build (scripts/voice.py, scripts/render_video.py): the committed recordings
# (release/casts/), the drawn slides, the charts from committed evidence and the local Piper voice render to
# a 1920x1080 H.264 + AAC video of exactly the timeline in docs/DEMO_SCRIPT.md (under 2:55), one caption per
# spoken sentence ending with the timeline, an end card that fills the whole frame, and an audible voice.
# A recording or a speech longer than its slot is refused instead of being sped up or cut.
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

if o=$(python3 scripts/voice.py 2>&1); then ok "voice clips ($o)"; else no "voice: $o"; fi
if python3 scripts/render_video.py --out "$tmp/v.mp4" --srt "$tmp/c.srt" > "$tmp/log" 2>&1; then ok "renders ($(tail -1 "$tmp/log"))"; else no "render failed: $(tail -3 "$tmp/log")"; fi
end=$(grep -E '^\| [0-9]+:[0-9]{2}-[0-9]+:[0-9]{2} \|' docs/DEMO_SCRIPT.md | tail -1 | sed -E 's/^\| [0-9]+:[0-9]{2}-([0-9]+):([0-9]{2}) .*/\1 \2/')
read -r mm ss <<< "$end"
want=$(printf '00:%02d:%02d.00' "$((mm))" "$((10#$ss))")
info=$("$FF" -hide_banner -i "$tmp/v.mp4" 2>&1)
grep -q "Duration: $want" <<< "$info"; [ $? = 0 ] && ok "duration $want (the timeline)" || no "duration: $(grep Duration <<< "$info"), timeline $want"
[ $((mm * 60 + 10#$ss)) -lt 175 ]; [ $? = 0 ] && ok "under 2:55" || no "timeline ends at $mm:$ss"
grep -qE 'Video: h264 .* 1920x1080' <<< "$info"; [ $? = 0 ] && ok "H.264 1920x1080" || no "video stream: $(grep Stream <<< "$info")"
grep -qE 'Audio: aac' <<< "$info"; [ $? = 0 ] && ok "AAC voice track" || no "audio stream: $(grep Stream <<< "$info")"
sent=$(cd scripts && python3 -B -c 'import video_timeline as v; print(sum(len(r["sentences"]) for r in v.timeline()))')
[ "$(grep -c -- ' --> ' "$tmp/c.srt")" = "$sent" ] && ok "one caption per spoken sentence ($sent)" || no "captions: $(grep -c -- ' --> ' "$tmp/c.srt") for $sent sentences"
grep -q -- "--> 00:0$mm:$ss,000$" "$tmp/c.srt" && ok "the last caption ends with the timeline" || no "last caption timing: $(grep -- '-->' "$tmp/c.srt" | tail -1)"
vol=$("$FF" -hide_banner -i "$tmp/v.mp4" -map 0:a -af volumedetect -f null - 2>&1 | sed -n 's/.*mean_volume: \(-*[0-9.]*\) dB/\1/p')
awk -v v="$vol" 'BEGIN { exit !(v != "" && v > -45) }'; [ $? = 0 ] && ok "the voice is audible (mean volume $vol dB)" || no "voice track silent or missing (mean volume '$vol' dB)"
# The end card fills the whole frame: no top bar, no caption bar (the background colour at both edges).
"$FF" -loglevel error -y -sseof -0.5 -i "$tmp/v.mp4" -frames:v 1 "$tmp/last.png"
edge=$(python3 -c 'import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
print(max(max(abs(a - b) for a, b in zip(im.getpixel((x, y)), (26, 26, 25))) for x in range(0, 1920, 40) for y in (10, 30, 1000, 1060)))' "$tmp/last.png")
[ "$edge" -le 6 ] && ok "the end card fills the whole frame (edge colour difference $edge)" || no "the last frame has bars at the top or bottom (difference $edge)"

# A recording longer than its slot is refused.
mkdir -p "$tmp/r"
printf '| Time | Scene | Show | Caption |\n|---|---|---|---|\n| 0:00-0:02 | 01-nodes | t | c |\n' > "$tmp/r/t.md"
if o=$(python3 scripts/render_video.py --timeline "$tmp/r/t.md" --no-voice --out "$tmp/r/x.mp4" --srt "$tmp/r/x.srt" 2>&1); then no "a recording longer than a 2 s slot is accepted"
elif grep -q 'recording is .* s, its slot is 2 s' <<< "$o"; then ok "a recording longer than its slot is refused"
else no "unexpected message: $o"; fi
# Speech longer than its slot is refused (a real sentence of the timeline in a 2 s slot).
s1=$(cd scripts && python3 -B -c 'import video_timeline as v; print(max((s for r in v.timeline() for s in r["sentences"]), key=len))')
printf '| Time | Scene | Show | Caption |\n|---|---|---|---|\n| 0:00-0:02 | compare | t | "%s" |\n' "$s1" > "$tmp/r/t2.md"
if o=$(python3 scripts/render_video.py --timeline "$tmp/r/t2.md" --out "$tmp/r/y.mp4" --srt "$tmp/r/y.srt" 2>&1); then no "speech longer than a 2 s slot is accepted"
elif grep -q 'the speech of scene compare takes' <<< "$o"; then ok "speech longer than its slot is refused"
else no "unexpected message: $o"; fi
# Unknown scene names are refused.
printf '| Time | Scene | Show | Caption |\n|---|---|---|---|\n| 0:00-0:02 | card | t | c |\n' > "$tmp/r/t3.md"
o=$(python3 scripts/render_video.py --timeline "$tmp/r/t3.md" --no-voice --out "$tmp/r/z.mp4" --srt "$tmp/r/z.srt" 2>&1)
grep -q "unknown scene 'card'" <<< "$o" && ok "an unknown scene is refused" || no "unknown scene: $o"

echo "render-video: $pass passed, $fail failed"
[ "$fail" = 0 ]
