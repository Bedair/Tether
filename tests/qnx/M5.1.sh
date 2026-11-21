#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M5.1 heartbeats, down detection, reconnect with back-off, /net/<node>/.status, fast recovery.
# The link is cut on node A with pf (the image's packet filter): every TCP packet from B:7755 is
# silently dropped, so A sees silence as after a cable cut (tests/qnx/target/cut.py). Times use A's
# monotonic clock and are upper bounds (they include the pfctl call). QEMU, not representative.
# Checks: down verdict within 3 heartbeats + 100 ms (700 ms); a request during the cut fails explicitly
# within its deadline; first successful request within 1 s after the link returns (10 runs, raw data
# in cut-runs.txt); idle reconnect follows the back-off 100 ms doubling to 2 s; status shows it all.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_start -v >/dev/null
CUT="sudo -n timeout 300 python3 tether/tests/cut.py"
num() { sed -n "s/.* $1=\\([0-9.]*\\).*/\\1/p"; }
le() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a <= b) }'; }

echo "== 1. 10 link cuts of 3 s with requests (heartbeat 200 ms, 3 misses, peer deadline 2000 ms)"
ta "cat $NET/.status | grep -E '^(state|heartbeat|rtt_us):'"
ta "$CUT 10 $NET $TB_IP 7755 3 $NET/data/share/hello.txt" | tee "$SCRATCH/cut-runs.txt"
n=$(grep -c '^run=' "$SCRATCH/cut-runs.txt")
[ "$n" = 10 ] && ! grep -q 'error=' "$SCRATCH/cut-runs.txt"; check $? "10 runs completed"
bad=0; while read -r l; do d=$(echo "$l" | num detect_ms); le "$d" 700 || bad=$((bad + 1)); done < <(grep '^run=' "$SCRATCH/cut-runs.txt")
[ "$bad" = 0 ]; check $? "down verdict within 3 heartbeats + 100 ms (700 ms) in every run ($bad over)"
[ "$(grep -c 'reason=link down: no heartbeat for 60[0-9] ms (3 missed)' "$SCRATCH/cut-runs.txt")" = 10 ]
check $? "every verdict comes from the heartbeat (no heartbeat for ~600 ms, 3 missed), not from a socket error"
bad=0; while read -r l; do
    r=$(echo "$l" | sed -n 's/.*during_cut=\([A-Z]*\) in \([0-9.]*\) ms.*/\1 \2/p')
    case "${r% *}" in EHOSTDOWN|ETIMEDOUT) le "${r#* }" 2100 || bad=$((bad + 1)) ;; *) bad=$((bad + 1)) ;; esac
done < <(grep '^run=' "$SCRATCH/cut-runs.txt")
[ "$bad" = 0 ]; check $? "a request during the cut fails explicitly (EHOSTDOWN or ETIMEDOUT) within its 2 s deadline"
bad=0; while read -r l; do r=$(echo "$l" | num recover_ms); le "$r" 1000 && echo "$l" | grep -q 'result=ok' || bad=$((bad + 1)); done < <(grep '^run=' "$SCRATCH/cut-runs.txt")
[ "$bad" = 0 ]; check $? "first successful request within 1 s after the link returns in every run ($bad over)"

echo "== 2. idle link (no requests), 10 s cut: back-off schedule and reconnect by itself"
ta 'wc -l < /tmp/tetherd.log' | tr -d ' ' >"$SCRATCH/mark"
ta "$CUT 1 $NET $TB_IP 7755 10 $NET/data/share/hello.txt idle" | tee "$SCRATCH/idle-run.txt"
from=$(cat "$SCRATCH/mark")
ta "tail -n +$((from + 1)) /tmp/tetherd.log | grep -E 'link down|next try in|link up'" | tee "$SCRATCH/idle-log.txt"
seq=$(sed -n 's/.*next try in \([0-9]*\) ms.*/\1/p' "$SCRATCH/idle-log.txt" | tr '\n' ' '); echo "back-off sequence: $seq"
echo "$seq" | grep -q '^100 200 400 800 1600 2000 ' ; check $? "back-off after the down verdict: 100 ms doubling to 2 s (then 2 s)"
r=$(num recover_ms <"$SCRATCH/idle-run.txt"); echo "idle recovery: ${r} ms after the link returned"
le "$r" 2700 && grep -q 'result=ok' "$SCRATCH/idle-run.txt"; check $? "an idle link reconnects by itself within back-off 2 s + one 500 ms attempt (+200 ms)"

echo "== 3. status after the runs"
ta "cat $NET/.status" | tee "$SCRATCH/status.txt"
[ "$(sed -n 's/^state: //p' "$SCRATCH/status.txt")" = up ] && [ "$(sed -n 's/^link_losses: //p' "$SCRATCH/status.txt")" = 11 ]
check $? "state up, link_losses 11 (10 + 1 idle cut)"
grep -qE '^reconnect: backoff_ms=0 next_try_in_ms=0$' "$SCRATCH/status.txt" && grep -qE '^last_outage_ms: [0-9]+$' "$SCRATCH/status.txt"
check $? "status shows the back-off reset after success and the last outage's length"
[ "$(sed -n 's/^in_flight: //p' "$SCRATCH/status.txt")" = 0 ] && [ "$(sed -n 's/^open_handles: //p' "$SCRATCH/status.txt")" = 0 ]
check $? "no request or handle leaked over 11 outages"
ta "cat $NET/data/share/hello.txt" | grep -q 'hello from node B'; check $? "the link serves normally afterwards"
grep '^summary' "$SCRATCH/cut-runs.txt"
tether_stop
finish
