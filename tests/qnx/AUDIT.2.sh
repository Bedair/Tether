#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# AUDIT.2 priority across nodes (M5.3), repeated: 5 runs with priority propagation and 5 without, under
# identical load, alternated in the order P N N P P N N P P N (ABBA, so neither mode always runs first).
# Each run: B's tetherd restarted with the mode's policy (P: export priority [10, 40] as shipped;
# N: [10, 10], everything on B at 10), the link waited for, one warm-up read, the same load on B as M5.3
# (two duty-cycle hogs 20 ms busy / 5 ms idle at priority 15), then node A measures open+read+close on
# /net/qnxqemu-b/dev/demo_sensor, 200 samples at priority 30 and 200 at priority 10 (tests/qnx/target/rtt.py),
# then the load is stopped. One idle run per mode at the start gives the no-load baseline.
# Raw samples (microseconds) in rtt-<run>-<mode>-p<prio>.txt, one summary line per case in summary.txt,
# median and spread (min-max) of p50 and p99 per mode in stats.txt. Run with
# make verify-qnx TESTS=AUDIT.2 EVIDENCE_ROOT=evidence. QEMU, not representative.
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
load_on() { tb "for i in 1 2; do sudo -n sh -c 'nohup on -p 15 python3 tether/tests/hog.py 20 5 60 >/dev/null 2>&1 &'; done; sleep 0.5
               sudo -n pidin -F '%a %b %p %N' | grep -c python3"; }
load_off() { tb 'sudo -n slay -f -Q python3 >/dev/null 2>&1; true'; sleep 0.5; }
exporter_mode() {  # exporter_mode P|N: restart B's tetherd with that mode's policy, wait for the link
    local pol=$POLICY
    [ "$1" = N ] && pol=/tmp/policy-noprio.yaml
    tb "sudo -n slay -f -Q tetherd; sleep 0.5; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c $pol > /tmp/tetherd.log 2>&1 &'"
    wait_link_up 10 || echo "link did not come up within 10 s (mode $1)"
    ta "cat $S >/dev/null"
    tb 'grep "I/O thread" /tmp/tetherd.log | tail -1'
}
: >"$SCRATCH/summary.txt"

tether_start >/dev/null
tb "sudo -n sed 's/priority: \\[10, 40\\]/priority: [10, 10]/' $POLICY > /tmp/policy-noprio.yaml; grep -c 'priority: \\[10, 10\\]' /tmp/policy-noprio.yaml"
tb "grep -c 'priority: \\[10, 40\\]' $POLICY"
load_off

echo "== idle baseline per mode (no load)"
for m in P N; do
    exporter_mode $m
    measure "idle-$m-p30" 30
done

echo "== 10 loaded runs, order P N N P P N N P P N"
run=0
for m in P N N P P N N P P N; do
    run=$((run + 1))
    echo "-- run $run mode $m ($(date '+%F %T'))"
    exporter_mode $m
    echo "hogs running on B: $(load_on)"
    measure "run$run-$m-p30" 30
    measure "run$run-$m-p10" 10
    load_off
done
tb 'rm -f /tmp/policy-noprio.yaml'
tether_stop

echo "== results"
cat "$SCRATCH/summary.txt"
python3 -I - "$SCRATCH/summary.txt" > "$SCRATCH/stats.txt" <<'EOF'
import re, statistics, sys
rows = {}
for line in open(sys.argv[1]):
    m = re.match(r"run\d+-([PN])-p(\d+): rtt n=\d+ prio=\d+ p50=(\d+) p90=\d+ p99=(\d+) max=\d+ errors=(\d+)", line)
    if m:
        rows.setdefault((m.group(1), m.group(2)), []).append((int(m.group(3)), int(m.group(4))))
name = {"P": "with propagation [10,40]", "N": "without propagation [10,10]"}
for prio in ("30", "10"):
    for mode in ("P", "N"):
        v = rows.get((mode, prio), [])
        p50 = [a for a, _ in v]; p99 = [b for _, b in v]
        if not v:
            print("prio %s %s: no data" % (prio, name[mode])); continue
        print("prio %s %s: runs=%d p50 median=%d min=%d max=%d | p99 median=%d min=%d max=%d (us)" % (
            prio, name[mode], len(v), statistics.median(p50), min(p50), max(p50),
            statistics.median(p99), min(p99), max(p99)))
EOF
echo "== median and spread over the runs (QEMU, not representative)"
cat "$SCRATCH/stats.txt"
med() { sed -n "s/^prio $1 $2 propagation.* p50 median=\\([0-9]*\\) min=\\([0-9]*\\) max=\\([0-9]*\\) .*/\\$3/p" "$SCRATCH/stats.txt"; }
idle30=$(sed -n 's/^idle-P-p30: .* p50=\([0-9]*\) .*/\1/p' "$SCRATCH/summary.txt")
p30med=$(med 30 with 1); p30max=$(med 30 with 3); n30med=$(med 30 without 1); n30min=$(med 30 without 2)
p10med=$(med 10 with 1)
echo "idle P p30 p50=$idle30 | P p30 p50 median=$p30med max=$p30max | N p30 p50 median=$n30med min=$n30min | P p10 p50 median=$p10med"
[ "$(grep -c '^run.*errors=0$' "$SCRATCH/summary.txt")" = 20 ] && [ "$(grep -c '^idle.*errors=0$' "$SCRATCH/summary.txt")" = 2 ]
check $? "all 22 x $N requests succeeded"
[ "$(grep -c '^run[0-9]*-P-' "$SCRATCH/summary.txt")" = 10 ] && [ "$(grep -c '^run[0-9]*-N-' "$SCRATCH/summary.txt")" = 10 ]
check $? "5 runs per mode, 2 priorities each"
[ $((p30med * 2)) -lt "$n30med" ]; check $? "median p50 of the priority-30 client: with propagation more than 2x lower than without ($p30med vs $n30med us)"
[ "$p30max" -lt "$n30min" ]; check $? "every run with propagation beats every run without, priority 30 (worst with $p30max us < best without $n30min us)"
[ "$p30med" -le $((idle30 + 3000)) ]; check $? "with propagation the priority-30 client under load stays within 3 ms of its no-load p50 (median $p30med vs idle $idle30 us)"
[ $((p30med * 2)) -lt "$p10med" ]; check $? "with propagation the priority-30 client is more than 2x faster than priority 10 under the same load (median $p30med vs $p10med us)"
finish
