#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Record the terminal scenes (demo/NN-name.sh) on the two QEMU nodes with asciinema, into release/casts/.
#   demo/record.sh [NN-name...]   (default: every demo/NN-name.sh; run demo/00-setup.sh first)
# 88x20 terminal (the renderer draws it at a large font). Each scene is paced with its own DEMO_PAUSE
# (seconds after each command) so the real recording fills most of its slot in docs/DEMO_SCRIPT.md;
# scripts/render_video.py holds the last frame for the rest and refuses a recording longer than its slot.
# Nothing is sped up.
set -u
cd "$(dirname "$0")/.." || exit 1
AC=$(command -v asciinema || echo "$HOME/.local/bin/asciinema")
[ -x "$AC" ] || { echo "record: asciinema not found. fix: pip install --user asciinema"; exit 1; }
mkdir -p release/casts
pause_of() {  # (slot - 1.5 s - run time) / number of commands
    case "$1" in 01-nodes) echo 2.0 ;; 02-export) echo 2.6 ;; 03-use) echo 3.0 ;; 04-deny) echo 2.9 ;;
                 05-cut) echo 2.7 ;; 06-restart) echo 1.5 ;; *) echo 1 ;; esac
}
scenes=("$@")
if [ ${#scenes[@]} -eq 0 ]; then
    for f in demo/[0-9][0-9]-*.sh; do n=$(basename "$f" .sh); [ "$n" = 00-setup ] || scenes+=("$n"); done
fi
for n in "${scenes[@]}"; do
    [ -x "demo/$n.sh" ] || { echo "record: no demo/$n.sh"; exit 2; }
    p=$(pause_of "$n")
    rm -f "release/casts/$n.cast"
    DEMO_PAUSE=$p "$AC" rec --overwrite -q --cols 88 --rows 20 -c "demo/$n.sh" "release/casts/$n.cast" \
        < /dev/null > /dev/null 2>&1 || { echo "record: scene $n failed"; exit 1; }
    len=$(tail -1 "release/casts/$n.cast" | sed 's/^\[\([0-9.]*\),.*/\1/')
    echo "record: $n: DEMO_PAUSE=$p, $len s, $(($(wc -l < "release/casts/$n.cast") - 1)) output events"
done
