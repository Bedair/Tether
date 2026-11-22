#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M7.3 remote readiness: select(), poll() and ionotify() on /net/<node> paths wait for a real condition on
# node B (its FIFO, served by QNX's pipe manager), wake when it is met, never report a false readiness,
# do not busy-poll, wake with the error when the link is lost, and leave nothing behind when the waiting
# client is killed. Latency numbers: QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_start
F=$NET/data/share/fifo
P=tether/tests/notify-probe
ta "cat $NET/data/share/hello.txt" >/dev/null
audit_polls() { tb "sudo -n grep -c 'op=poll path=/data/share/fifo' /data/tether/audit.log; true"; }
# wait_ms of a probe line, as an integer
wait_of() { sed -n 's/.* wait_ms=\([0-9]*\)\..*/\1/p' <<< "$1"; }

echo "== 1. select, poll and ionotify wait for data written 1.5 s later"
for m in select poll ionotify; do
    out=$(ta "$P $m in $F $F 1500 5000"); echo "$out"
    w=$(wait_of "$out")
    grep -q "ready=1 .*read=5 data=tick" <<< "$out" && [ -n "$w" ] && [ "$w" -ge 1490 ] && [ "$w" -lt 1800 ]
    check $? "$m: wakes when the data arrives (after ${w} ms, write at 1500 ms) and reads it"
done

echo "== 2. data already there: ready at once"
for m in select poll ionotify; do
    out=$(ta "$P $m in $F $F 0 5000"); echo "$out"
    w=$(wait_of "$out")
    grep -q "ready=1 .*data=tick" <<< "$out" && [ -n "$w" ] && [ "$w" -lt 100 ]
    check $? "$m: data written before the wait -> ready in ${w} ms"
done

echo "== 3. no data for 6 s (three deadline windows): no false readiness, no busy polling"
n0=$(audit_polls)
out=$(ta "$P poll in $F $F -1 6000"); echo "$out"
n1=$(audit_polls)
w=$(wait_of "$out")
grep -q "ready=0" <<< "$out" && [ -n "$w" ] && [ "$w" -ge 5990 ]; check $? "poll() times out after ${w} ms with nothing ready"
polls=$((n1 - n0)); echo "POLL requests audited on B during the wait: $polls"
[ "$polls" -ge 2 ] && [ "$polls" -le 5 ]; check $? "the proxy re-polls once per deadline window ($polls POLL requests in 6 s, 2..5 expected)"
tb "sudo -n grep 'op=poll' /data/tether/audit.log | tail -2"

echo "== 4. write readiness"
out=$(ta "$P select out $NET/dev/null - -1 3000; $P poll out $NET/dev/null - -1 3000; $P ionotify out $NET/dev/null - -1 3000"); echo "$out"
[ "$(grep -c 'cond=out ready=1' <<< "$out")" = 3 ]; check $? "select, poll and ionotify report $NET/dev/null writable"

echo "== 5. write-to-wake latency, 20 runs (QEMU, not representative), and the same on B without Tether"
: > "$SCRATCH/wake-runs.txt"
for i in $(seq 1 20); do
    ta "$P select in $F $F 300 3000" | sed "s/^/run=$i remote /" >> "$SCRATCH/wake-runs.txt"
    tb "tether/tests/notify-probe select in /data/share/fifo /data/share/fifo 300 3000" | sed "s/^/run=$i local-on-B /" >> "$SCRATCH/wake-runs.txt"
done
summ() { grep " $1 " "$SCRATCH/wake-runs.txt" | sed -n 's/.* wake_ms=\([0-9.]*\).*/\1/p' | sort -n |
         awk -v k="$1" '{v[NR]=$1} END {if (NR) printf "%s n=%d min=%s p50=%s max=%s\n", k, NR, v[1], v[int((NR+1)/2)], v[NR]}'; }
summ remote | tee "$SCRATCH/wake-summary.txt"; summ local-on-B | tee -a "$SCRATCH/wake-summary.txt"
[ "$(grep -c ' remote .*ready=1 .*data=tick' "$SCRATCH/wake-runs.txt")" = 20 ]; check $? "20 of 20 remote waits woke with the data"
max=$(sed -n 's/^remote .* max=\([0-9]*\).*/\1/p' "$SCRATCH/wake-summary.txt")
[ -n "$max" ] && [ "$max" -lt 200 ]; check $? "remote write-to-wake under 200 ms in every run (max ${max} ms)"

echo "== 6. unchanged programs: Python's select module, and the local .status file"
out=$(ta "python3 -c '
import os, select, time, threading
f = \"$F\"
w = os.open(f, os.O_RDWR); r = os.open(f, os.O_RDONLY)
threading.Timer(1.0, lambda: os.write(w, b\"py-tick\\n\")).start()
t = time.monotonic(); rl, _, _ = select.select([r], [], [], 5.0); dt = time.monotonic() - t
print(\"python select: ready=%d after %.0f ms data=%s\" % (len(rl), dt * 1000, os.read(r, 64).decode().strip() if rl else \"-\"))
s = os.open(\"$NET/.status\", os.O_RDONLY)
print(\"status select: ready=%d\" % len(select.select([s], [], [], 2.0)[0]))
'"); echo "$out"
grep -qE '^python select: ready=1 after 1[0-2][0-9][0-9] ms data=py-tick$' <<< "$out"; check $? "python3 select.select() on a remote FIFO wakes with the data"
grep -q '^status select: ready=1$' <<< "$out"; check $? "$NET/.status is readable at once"
[ "$(status_field link_losses)" = 0 ]; check $? "the link stayed up during sections 1-6"

echo "== 7. the waiting client is killed: its POLL is cancelled, nothing is left"
ta "$P select in $F $F -1 20000 > /dev/null & pid=\$!; sleep 1
    echo armed: \$(grep -E '^(in_flight|open_handles):' $NET/.status | tr '\n' ' ')
    kill -9 \$pid; sleep 2.5
    echo after: \$(grep -E '^(in_flight|open_handles):' $NET/.status | tr '\n' ' ')" | tee "$SCRATCH/k"
grep -q '^armed: in_flight: 1 open_handles: 2' "$SCRATCH/k"; check $? "while armed: one POLL in flight, two handles open"
grep -q '^after: in_flight: 0 open_handles: 0' "$SCRATCH/k"; check $? "after the kill: nothing in flight, no handle left on A"
w=$(tb 'sudo -n pidin -p tetherd -F "%a %U" | awk "\$2==901{print \$1}" | head -1')
! tb "sudo -n pidin -p $w fds" | grep -q 'share/fifo'; check $? "the worker on B holds no FIFO descriptor"

echo "== 7b. more armed handles than the long-poll cap: polled in turn (AUDIT.4)"
# A's peer max_inflight is 64, so at most 16 long-polls run at once (docs/LIMITATIONS.md). One select() arms
# 24 handles on 24 FIFOs of B for 3 s, then data is written to the FIFO armed first. It must be seen
# within one deadline window (2 s) plus margin, and no more than 16 POLLs may be in flight meanwhile.
cap=$(( $(sed -n 's/.*max_inflight: \([0-9]*\).*/\1/p' logs/policy-a.yaml | head -1) / 4 ))
tb 'for i in $(seq -w 0 23); do sudo -n rm -f /data/share/pq$i; sudo -n mkfifo /data/share/pq$i; sudo -n chmod 0666 /data/share/pq$i; done; ls -l /data/share | grep -c "^prw-rw-rw-.* pq"'
out=$(ta "python3 -c '
import os, select, time, threading
base = \"$NET/data/share/pq%02d\"
fds = [os.open(base % i, os.O_RDWR) for i in range(24)]
wfd = os.open(base % 0, os.O_RDWR)
res = {}
def later():
    time.sleep(3.0)
    res[\"armed\"] = [l.strip() for l in open(\"$NET/.status\") if l.startswith(\"in_flight:\")][0]
    res[\"t\"] = time.monotonic() - t0
    os.write(wfd, b\"x\\n\")
t0 = time.monotonic()
threading.Thread(target=later).start()
r, _, _ = select.select(fds, [], [], 10.0)
dt = time.monotonic() - t0
print(\"cap select: armed=24 %s ready=%s write_at_ms=%.0f after_write_ms=%.0f\" % (
    res.get(\"armed\"), [fds.index(x) for x in r], res[\"t\"] * 1000, (dt - res[\"t\"]) * 1000))
'"); echo "$out"
fl=$(sed -n 's/.*in_flight: \([0-9]*\).*/\1/p' <<< "$out"); aw=$(sed -n 's/.*after_write_ms=\([0-9]*\).*/\1/p' <<< "$out")
[ -n "$fl" ] && [ "$fl" -ge 1 ] && [ "$fl" -le "$cap" ]; check $? "24 armed handles: ${fl} long-polls in flight, at most the cap of $cap"
grep -q 'ready=\[0\]' <<< "$out" && [ -n "$aw" ] && [ "$aw" -le 2500 ]
check $? "the handle armed first (beyond the cap) is polled in turn: data seen ${aw} ms after the write (limit 2500)"
tb 'for i in $(seq -w 0 23); do sudo -n rm -f /data/share/pq$i; done'

echo "== 7c. a stale 'readable' (docs/LIMITATIONS.md): another reader on B takes the data first (AUDIT.4)"
# A sees its handle readable; then a local reader on B consumes the data (A's probe waits for the file
# /tmp/m73c.go to disappear before it reads). A's read then waits for data like any FIFO read and ends at
# Tether's 2 s deadline with ETIMEDOUT, not with a hang.
ta "rm -f /tmp/m73c.go; python3 -u -c '
import os, select, time
fd = os.open(\"$F\", os.O_RDWR)
w = os.open(\"$F\", os.O_RDWR)
os.write(w, b\"stale\\n\")
r, _, _ = select.select([fd], [], [], 5.0)
print(\"select ready=%d\" % len(r))
open(\"/tmp/m73c.go\", \"w\").close()
end = time.monotonic() + 10
while os.path.exists(\"/tmp/m73c.go\") and time.monotonic() < end:
    time.sleep(0.05)
st = lambda: \" \".join(l.strip() for l in open(\"$NET/.status\") if l.split(\":\")[0] in (\"requests\", \"timeouts\", \"unblocks\"))
print(\"status before read:\", st())
t = time.monotonic()
try:
    n = len(os.read(fd, 64)); e = \"-\"
except OSError as x:
    n = -1; e = x.errno
print(\"read after B took the data: n=%d errno=%s after_ms=%.0f\" % (n, e, (time.monotonic() - t) * 1000))
print(\"status after read:\", st())
'" > "$SCRATCH/stale.txt" 2>&1 &
i=0; until ta 'test -e /tmp/m73c.go' || [ $i -ge 50 ]; do sleep 0.2; i=$((i + 1)); done
tb "sudo -n dd if=/data/share/fifo bs=6 count=1 2>/dev/null | od -c | head -1"
ta 'rm -f /tmp/m73c.go'
wait
cat "$SCRATCH/stale.txt"
grep -q 'select ready=1' "$SCRATCH/stale.txt"; check $? "A's select() reports the remote FIFO readable"
ms=$(sed -n 's/.*n=-1 errno=260 after_ms=\([0-9]*\).*/\1/p' "$SCRATCH/stale.txt")
[ -n "$ms" ] && [ "$ms" -ge 1900 ] && [ "$ms" -le 2300 ]
check $? "after B's local reader took the data, A's read ends at the deadline with ETIMEDOUT (${ms} ms), no hang"

echo "== 8. B's tetherd killed while a client waits: the wait ends with the error"
ta "$P select in $F $F -1 15000 > /tmp/m73.out 2>&1 &"
sleep 2
tb 'sudo -n slay -f -s KILL tetherd'
sleep 3
out=$(ta 'cat /tmp/m73.out'); echo "$out"
w=$(wait_of "$out")
grep -q 'ready=1 .*read_err=ENOTCONN' <<< "$out" && [ -n "$w" ] && [ "$w" -lt 4500 ]
check $? "select() returns (after ${w} ms, B killed at ~2000 ms) and the read reports ENOTCONN"
tether_stop
finish
