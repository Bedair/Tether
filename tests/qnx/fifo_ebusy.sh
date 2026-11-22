#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Platform observation, not a Tether check: QNX 8.0's pipe manager answers FIFO opens that arrive while
# other blocked opens of the same FIFO are being interrupted with EBUSY. Reproduced on node B with no
# Tether process running (tests/tools/fifo_busy.c). This is why M3.2's window check uses a slow device and
# M5.2 section 1 uses an 8 s deadline (docs/DECISIONS.md, 2026-11-22).
# Run: make verify-qnx TESTS=fifo_ebusy (not in the default set, which runs tests/qnx/M*.sh).
# The checks below only test the harness and the control case; the EBUSY count is reported, not checked.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
tether_stop
n=$(tb 'pidin -F "%N" | grep -c tetherd'); echo "tetherd processes on B: $n"
[ "$n" = 0 ]; check $? "no Tether process runs on B during the observation"

echo "== 1. 32 threads block in open() of a fresh FIFO; each is interrupted with SIGUSR2 and at once a"
echo "==    new thread opens the FIFO (interleave), 5 rounds; control: released by a writer"
: >"$SCRATCH/obs"
for r in 1 2 3 4 5; do
    tb "rm -f /data/share/xf; mkfifo /data/share/xf; echo \"round=$r mode=interleave\"; tether/tests/fifo-busy /data/share/xf 32 interleave; rm -f /data/share/xf" | tee -a "$SCRATCH/obs"
done
tb "rm -f /data/share/xf; mkfifo /data/share/xf; echo 'mode=writer'; tether/tests/fifo-busy /data/share/xf 32 writer; rm -f /data/share/xf" | tee "$SCRATCH/ctl"
rounds=$(grep -c '^batch=2 result=Resource busy' "$SCRATCH/obs")
busy=$(awk '/^batch=2 result=Resource busy/ { sub("count=", "", $NF); s += $NF } END { print s + 0 }' "$SCRATCH/obs")
stuck=$(grep -c "still blocked" "$SCRATCH/obs")
echo "OBSERVED (platform, not a check): EBUSY in $rounds of 5 interleave rounds, $busy of 160 new opens; rounds with openers still blocked after 3 s: $stuck"
[ "$(grep -c '^batch=. result=' "$SCRATCH/obs")" -ge 10 ]; check $? "fifo-busy ran all 5 interleave rounds and reported both batches"
grep -q '^batch=1 result=ok count=32' "$SCRATCH/ctl" && grep -q '^batch=2 result=ok count=32' "$SCRATCH/ctl"
check $? "control: when a writer releases the blocked opens, all 64 succeed (no EBUSY)"
left=$(tb 'sudo -n pidin -F "%N" | grep -c "fifo-busy"'); echo "fifo-busy processes left on B: $left"
[ "$left" = 0 ]; check $? "nothing left running on B"
finish
