#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M5.3 priority across nodes, measured before/after. Node A reads /net/qnxqemu-b/dev/demo_sensor
# (open+read+close, 200 samples, tests/qnx/target/rtt.py) from a client thread at priority 10 or 30.
# Load on B: two duty-cycle CPU hogs (20 ms busy / 5 ms idle, one per CPU, cycles aligned so both CPUs
# are idle in the same 5 ms window) at priority 15.
#   after:  export priority [10, 40]: requests are served at the client's priority (B's job thread,
#           and by priority inheritance the demo-sensor thread), B's link I/O thread runs at 40;
#   before: export priority [10, 10]: everything on B runs at 10, i.e. no priority propagation.
# Unaligned hogs made the load depend on their random relative phase (rounds of about 7 ms or 20 ms
# without propagation, docs/DECISIONS.md 2026-11-22). Each loaded mode is also measured in 3 rounds
# (fresh hogs each round) and the checks use the median p50. Raw samples (microseconds) in rtt-<case>.txt.
# QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
S=$NET/dev/demo_sensor
N=200
# shellcheck disable=SC2086
fetch() { scp -q $SSH_OPTS "qnxuser@$TA_IP:/tmp/rtt-$1.txt" "$SCRATCH/rtt-$1.txt"; ta "rm -f /tmp/rtt-$1.txt"; }
measure() {  # measure <case> <prio>: prints the summary line, keeps the raw samples
    ta "on -p $2 python3 tether/tests/rtt.py $N $S /tmp/rtt-$1.txt" | sed "s/^/$1: /" | tee -a "$SCRATCH/summary.txt"
    fetch "$1"
}
p50() { sed -n "s/^$1: .* p50=\\([0-9]*\\) .*/\\1/p" "$SCRATCH/summary.txt"; }
med3() { printf '%s\n' "$@" | sort -n | sed -n 2p; }  # median of 3
ROUNDS="1 2 3"
rounds() {  # rounds <mode>: 3 rounds of fresh load, then the priority-10 and the priority-30 client
    for r in $ROUNDS; do
        load_on 60
        measure "$1-load-r$r-p10" 10
        measure "$1-load-r$r-p30" 30
        load_off
    done
}
medp50() { med3 "$(p50 "$1-load-r1-$2")" "$(p50 "$1-load-r2-$2")" "$(p50 "$1-load-r3-$2")"; }
load_on() { tb "for i in 1 2; do sudo -n sh -c 'nohup on -p 15 python3 tether/tests/hog.py 20 5 $1 aligned >/dev/null 2>&1 &'; done; sleep 0.5
               sudo -n pidin -F '%a %b %p %N' | grep python3"; }
load_off() { tb 'sudo -n slay -f -Q python3 >/dev/null 2>&1; true'; sleep 0.5; }
: >"$SCRATCH/summary.txt"

echo "== after: export priority [10, 40]"
tether_start >/dev/null
ta "cat $S >/dev/null"
tb 'grep "I/O thread" /tmp/tetherd.log | tail -1'
measure idle-p10 10
measure idle-p30 30
rounds after

echo "== before: export priority [10, 10] (no propagation)"
tb "sudo -n sed 's/priority: \\[10, 40\\]/priority: [10, 10]/' $POLICY > /tmp/policy-noprio.yaml; grep -n 'priority' /tmp/policy-noprio.yaml"
tb "sudo -n slay -f -Q tetherd; sleep 0.5; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c /tmp/policy-noprio.yaml > /tmp/tetherd.log 2>&1 &'"
wait_link_up 10
ta "cat $S >/dev/null"
tb 'grep "I/O thread" /tmp/tetherd.log | tail -1'
rounds before

echo "== results (p50 in microseconds)"
cat "$SCRATCH/summary.txt"
i30=$(p50 idle-p30); a10=$(medp50 after p10); a30=$(medp50 after p30); b10=$(medp50 before p10); b30=$(medp50 before p30)
echo "idle p30=$i30 | median of 3 rounds: after: load p10=$a10 p30=$a30 | before: load p10=$b10 p30=$b30"
[ "$(grep -c 'errors=0$' "$SCRATCH/summary.txt")" = 14 ]; check $? "all 14 x $N requests succeeded"
[ $((a30 * 2)) -lt "$a10" ]; check $? "after: under load the priority-30 client is more than 2x faster than priority 10 (median p50 $a30 vs $a10 us)"
[ "$a30" -le $((i30 + 3000)) ]; check $? "after: the priority-30 client under load stays within 3 ms of its no-load p50 (median $a30 vs $i30 us)"
[ "$b30" -gt $((a30 * 2)) ]; check $? "before: without propagation the priority-30 client is delayed like the others (median p50 $b30 vs $a30 us after)"
tb 'rm -f /tmp/policy-noprio.yaml'
tether_stop
finish
