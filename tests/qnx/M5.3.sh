#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M5.3 priority across nodes, measured before/after. Node A reads /net/qnxqemu-b/dev/demo_sensor
# (open+read+close, 200 samples, tests/qnx/target/rtt.py) from a client thread at priority 10 or 30.
# Load on B: two duty-cycle CPU hogs (20 ms busy / 5 ms idle, one per CPU) at priority 15.
#   after:  export priority [10, 40]: requests are served at the client's priority (B's job thread,
#           and by priority inheritance the demo-sensor thread), B's link I/O thread runs at 40;
#   before: export priority [10, 10]: everything on B runs at 10, i.e. no priority propagation.
# Raw samples (microseconds) in rtt-<case>.txt. QEMU, not representative.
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
load_on() { tb "for i in 1 2; do sudo -n sh -c 'nohup on -p 15 python3 tether/tests/hog.py 20 5 $1 >/dev/null 2>&1 &'; done; sleep 0.5
               sudo -n pidin -F '%a %b %p %N' | grep python3"; }
load_off() { tb 'sudo -n slay -f -Q python3 >/dev/null 2>&1; true'; sleep 0.5; }
: >"$SCRATCH/summary.txt"

echo "== after: export priority [10, 40]"
tether_start >/dev/null
ta "cat $S >/dev/null"
tb 'grep "I/O thread" /tmp/tetherd.log | tail -1'
measure idle-p10 10
measure idle-p30 30
load_on 60
measure after-load-p10 10
measure after-load-p30 30
load_off

echo "== before: export priority [10, 10] (no propagation)"
tb "sudo -n sed 's/priority: \\[10, 40\\]/priority: [10, 10]/' $POLICY > /tmp/policy-noprio.yaml; grep -n 'priority' /tmp/policy-noprio.yaml"
tb "sudo -n slay -f -Q tetherd; sleep 0.5; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c /tmp/policy-noprio.yaml > /tmp/tetherd.log 2>&1 &'"
wait_link_up 10
ta "cat $S >/dev/null"
tb 'grep "I/O thread" /tmp/tetherd.log | tail -1'
load_on 60
measure before-load-p10 10
measure before-load-p30 30
load_off

echo "== results (p50 in microseconds)"
cat "$SCRATCH/summary.txt"
i30=$(p50 idle-p30); a10=$(p50 after-load-p10); a30=$(p50 after-load-p30); b10=$(p50 before-load-p10); b30=$(p50 before-load-p30)
echo "idle p30=$i30 | after: load p10=$a10 p30=$a30 | before: load p10=$b10 p30=$b30"
[ "$(grep -c 'errors=0$' "$SCRATCH/summary.txt")" = 6 ]; check $? "all 6 x $N requests succeeded"
[ $((a30 * 2)) -lt "$a10" ]; check $? "after: under load the priority-30 client is more than 2x faster than priority 10 (p50 $a30 vs $a10 us)"
[ "$a30" -le $((i30 + 3000)) ]; check $? "after: the priority-30 client under load stays within 3 ms of its no-load p50 ($a30 vs $i30 us)"
[ "$b30" -gt $((a30 * 2)) ]; check $? "before: without propagation the priority-30 client is delayed like the others (p50 $b30 vs $a30 us after)"
tb 'rm -f /tmp/policy-noprio.yaml'
tether_stop
finish
