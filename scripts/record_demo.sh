#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Record every demo scene (scripts/demo.sh) on the two QEMU nodes with asciinema, into release/casts/.
#   scripts/record_demo.sh [scene...]   (default: 1-7; run scripts/demo.sh setup first)
# Each scene is paced with its own DEMO_PAUSE (seconds after each command) so the real recording fills
# most of its slot in docs/DEMO_SCRIPT.md; scripts/render_video.py holds the last frame for the rest and
# refuses a recording that is longer than its slot. Nothing is sped up.
set -u
cd "$(dirname "$0")/.." || exit 1
AC=$(command -v asciinema || echo "$HOME/.local/bin/asciinema")
[ -x "$AC" ] || { echo "record: asciinema not found. fix: pip install --user asciinema"; exit 1; }
mkdir -p release/casts
pause_of() {  # slot minus run time, spread over the scene's commands, with ~1.5 s to spare
    case "$1" in 1) echo 3.9 ;; 2) echo 8.8 ;; 3) echo 7.4 ;; 4) echo 5.5 ;; 5) echo 8.9 ;; 6) echo 7.7 ;; 7) echo 3.6 ;; esac
}
scenes=("$@"); [ ${#scenes[@]} -eq 0 ] && scenes=(1 2 3 4 5 6 7)
for n in "${scenes[@]}"; do
    p=$(pause_of "$n"); [ -n "$p" ] || { echo "record: no scene $n"; exit 2; }
    DEMO_PAUSE=$p "$AC" rec --overwrite -q --cols 120 --rows 30 -c "scripts/demo.sh $n" "release/casts/scene$n.cast" \
        < /dev/null > /dev/null 2>&1 || { echo "record: scene $n failed"; exit 1; }
    len=$(tail -1 "release/casts/scene$n.cast" | sed 's/^\[\([0-9.]*\),.*/\1/')
    echo "record: scene $n: DEMO_PAUSE=$p, $len s, $(($(wc -l < "release/casts/scene$n.cast") - 1)) output events"
done
