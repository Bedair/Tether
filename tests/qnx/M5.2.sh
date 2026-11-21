#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M5.2 failure tests: link cut, peer kill, tetherd restart on either side, 64 concurrent clients.
# Held handles: /data/share/hello.txt (stateful: must fail with ENOTCONN and stay failed) and
# /dev/demo_sensor (reopen: stateless: must work again after the reconnect), via tests/qnx/target/hold.py.
# The link cut drops every packet from B:7755 on A with pf (see tests/qnx/target/cut.py).
# Timings: QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
F=$NET/data/share/hello.txt
S=$NET/dev/demo_sensor
HOLD="python3 tether/tests/hold.py"
start_a() {  # $1: policy file on A
    ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c $1 > /tmp/tetherd.log 2>&1 &'"
    wait_link_up 10
}
start_b() { tb "sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c ${1:-$POLICY} > /tmp/tetherd.log 2>&1 &'"; }
seq_of() { sed -n "s|^final path=$1 sequence=\\([^ ]*\\) .*|\\1|p" "$2"; }
pids_b() { tb "sudo -n pidin -F '%a %N' | grep -E 'slogger2|io-sock|sshd\$|demo-sensor|demo_dev' | sort | tr -s ' ' | tr '\n' ';'"; }
cut_rules="block drop in quick proto tcp from $TB_IP port 7755 to any\npass in all no state\npass out all no state"

tether_start >/dev/null
ta "sudo -n cat $POLICY | sed 's/max_inflight: 64/max_inflight: 32/' > /tmp/policy-w32.yaml; chmod 0644 /tmp/policy-w32.yaml; grep max_inflight /tmp/policy-w32.yaml"
# Section 1 runs with an 8 s deadline on both sides (A's peer timeout_ms and B's /data/share export):
# the FIFO writer is opened from the host over ssh, which can take more than a second on QEMU, and a
# writer that comes after the 2 s deadline is a different test: the held opens are then interrupted,
# and QNX's pipe manager answers opens of a FIFO that arrive while other blocked opens of it are being
# interrupted with EBUSY (shown without Tether by tests/tools/fifo_busy.c, docs/DECISIONS.md).
ta "sed 's/timeout_ms: 2000/timeout_ms: 8000/' /tmp/policy-w32.yaml > /tmp/policy-w32-8s.yaml; chmod 0644 /tmp/policy-w32-8s.yaml; grep -o 'timeout_ms: [0-9]*, max_inflight: [0-9]*' /tmp/policy-w32-8s.yaml"
tb "sudo -n cat $POLICY | awk '{print} /^  - path: \\/data\\/share\$/ {print \"    timeout_ms: 8000\"}' > /tmp/policy-b-8s.yaml; chmod 0644 /tmp/policy-b-8s.yaml; grep -A1 'path: /data/share\$' /tmp/policy-b-8s.yaml"
ta 'sudo -n slay -f -Q tetherd; sleep 0.5'
tb 'sudo -n slay -f -Q tetherd; sleep 0.5'
start_b /tmp/policy-b-8s.yaml
start_a /tmp/policy-w32-8s.yaml

echo "== 1. 64 concurrent clients (client window max_inflight 32 = B's max_inflight_per_peer 32)"
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
ta "python3 tether/tests/tt.py par-open 64 $F read" | tee "$SCRATCH/c64"
grep -q '^ok count=64 ' "$SCRATCH/c64"; check $? "64 threads open+read at the same time: all 64 succeed"
ta "i=0; while [ \$i -lt 64 ]; do cat $F > /tmp/c\$i.out 2>&1 & i=\$((i+1)); done; wait
    n=0; for f in /tmp/c*.out; do grep -q 'hello from node B' \$f && n=\$((n+1)); done; rm -f /tmp/c*.out; echo ok=\$n" | tee "$SCRATCH/c64p"
grep -q 'ok=64' "$SCRATCH/c64p"; check $? "64 concurrent cat processes: all 64 get the data"
# 64 opens of B's FIFO block in B's exporter until a writer appears: they hold their slots, so the
# window decides who waits. The writer is triggered by state, not by a timer (a fixed 1.4 s delay raced
# with ssh and Python start-up on A and let late opens find the writer already there): A polls its own
# .status every 50 ms until at least $1 requests are sent to B and $2 wait in A's window, prints the
# peak, and only then does the host open the writer on B (held 2 s). Deadline 2 s from each open.
fifo64() {  # $1: sent to wait for, $2: waiting to wait for
    local out="$SCRATCH/fifo64.raw"
    : > "$out"
    ta "python3 tether/tests/tt.py par-open 64 $NET/data/share/fifo > /tmp/f64.out 2>&1 & pid=\$!
        i=0; s=0; w=0
        while [ \$i -lt 160 ]; do
            l=\$(grep '^window:' $NET/.status)
            s=\$(echo \"\$l\" | sed -n 's/.* sent=\\([0-9]*\\).*/\\1/p'); w=\$(echo \"\$l\" | sed -n 's/.* waiting=\\([0-9]*\\).*/\\1/p')
            [ \"\${s:-0}\" -ge $1 ] && [ \"\${w:-0}\" -ge $2 ] && break
            sleep 0.05; i=\$((i+1))
        done
        echo \"trigger: sent=\$s waiting=\$w after \$((i * 50)) ms of polling\"
        wait \$pid; cat /tmp/f64.out; rm -f /tmp/f64.out" > "$out" 2>&1 &
    local job=$!
    for _ in $(seq 1 100); do grep -q '^trigger:' "$out" && break; sleep 0.05; done
    tb "sudo -n sh -c 'exec 3> /data/share/fifo; sleep 2' > /dev/null 2>&1 &"
    wait "$job"
    grep '^trigger:' "$out" >&2
    grep -v '^trigger:' "$out"
}
waited() { status_field window | sed -n 's/.*waited_total=\([0-9]*\).*/\1/p'; }
w0=$(waited)   # the fast clients above may already have waited a little
echo "before the FIFO run: requests=$(status_field requests) waited_total=$w0"
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
fifo64 32 32 2> "$SCRATCH/trig" | tee "$SCRATCH/f64"; cat "$SCRATCH/trig"
grep -q "^trigger: sent=32 waiting=32 " "$SCRATCH/trig"; check $? "the window filled: 32 opens held on B and 32 waiting on A before the writer appeared"
grep -q '^ok count=64 ' "$SCRATCH/f64" && [ "$(grep -c . "$SCRATCH/f64")" = 1 ]; check $? "64 concurrent blocking opens (FIFO): all 64 succeed once the writer appears"
w=$(status_field window); w1=$(waited); echo "window: $w (waited before: $w0); requests now: $(status_field requests)"
# At least the 32 opens beyond the window wait; a client's generic devctl after open (denied on this
# export, seen in some runs) is a request too and may wait as well.
echo "$w" | grep -qE 'max_inflight=32 sent=0 waiting=0 ' && [ $((w1 - w0)) -ge 32 ]; check $? "requests beyond the window waited on A ($((w1 - w0)) waits), none is left"
tb 'sudo -n cut -d" " -f3,4,5 /data/tether/audit.log | sort | uniq -c'
! tb 'sudo -n grep -q "too many requests in flight" /data/tether/audit.log'; check $? "B never had to refuse a request (no EAGAIN from B's limit)"
sleep 2.5
echo "control: the same with the client window above B's limit (max_inflight 64)"
ta 'sudo -n slay -f -Q tetherd; sleep 0.5'
ta "sudo -n cat $POLICY | sed 's/timeout_ms: 2000/timeout_ms: 8000/' > /tmp/policy-8s.yaml; chmod 0644 /tmp/policy-8s.yaml; grep -o 'timeout_ms: [0-9]*, max_inflight: [0-9]*' /tmp/policy-8s.yaml"
start_a /tmp/policy-8s.yaml
fifo64 32 0 2> "$SCRATCH/trigc" | tee "$SCRATCH/f64c"; cat "$SCRATCH/trigc"
grep -q '^EAGAIN count=' "$SCRATCH/f64c"; check $? "without the window B refuses the excess and clients see EAGAIN"
sleep 2.5
ta 'sudo -n slay -f -Q tetherd; sleep 0.5'
tb 'sudo -n slay -f -Q tetherd; sleep 0.5'
start_b
start_a /tmp/policy-w32.yaml

echo "== 2. link cut (4 s) with held handles"
ta "printf '$cut_rules\n' > /tmp/cut.pf; sudo -n pfctl -q -f /tmp/cut.pf 2>/dev/null; true"
ta "$HOLD 9 $F $S > /tmp/hold.out 2>&1 &
    sleep 1.5; sudo -n pfctl -q -F states 2>/dev/null; sudo -n pfctl -q -e; sleep 4; sudo -n pfctl -q -d; sleep 4.5
    r=\$(python3 tether/tests/tt.py time-open $F); echo \"new open after the cut: \$r\"; cat /tmp/hold.out" | tee "$SCRATCH/cut"
[ "$(seq_of "$F" "$SCRATCH/cut")" = "ok,ENOTCONN" ]; check $? "stateful handle: ok, then ENOTCONN, and it stays failed after the reconnect"
s=$(seq_of "$S" "$SCRATCH/cut"); echo "stateless sequence: $s"
echo "$s" | grep -qE '^ok,[A-Z]+(,[A-Z]+)*,ok$'; check $? "stateless handle (reopen: stateless): fails during the cut, works again after the reconnect"
grep -q '^new open after the cut: ok' "$SCRATCH/cut"; check $? "a new open works after the cut"
[ "$(status_field reopens)" -ge 1 ]; check $? "status counts the stateless reopen (reopens=$(status_field reopens))"

echo "== 3. peer kill: every tetherd process on B gets SIGKILL"
before=$(pids_b)
ta "$HOLD 8 $F $S > /tmp/hold.out 2>&1 & sleep 1.5; echo started" >/dev/null
# shellcheck disable=SC2016
tb 'sudo -n slay -9 -f -Q tetherd; sleep 0.3; n=$(sudo -n pidin -F "%N" | grep -c tetherd); echo "tetherd processes on B: $n"'
r=$(ta "sleep 0.7; sed -n 's/^state: //p' $NET/.status; python3 tether/tests/tt.py time-open $F"); echo "$r"
echo "$r" | head -1 | grep -qE '^(down|connecting)$'; check $? "A sees the link down within 1 s of the kill"
ms=$(echo "$r" | sed -n 's/^EHOSTDOWN in \([0-9]*\).*/\1/p')
[ -n "$ms" ] && [ "$ms" -lt 600 ]; check $? "a new open fails with EHOSTDOWN, fast (${ms:-?} ms; B refuses the connection)"
start_b; sleep 1
r=$(ta "python3 - <<'EOF'
import os, time
t = time.monotonic()
while time.monotonic() - t < 5:
    try:
        fd = os.open('$F', os.O_RDONLY); os.read(fd, 64); os.close(fd); print('first ok after %.0f ms of retries' % ((time.monotonic() - t) * 1000)); break
    except OSError:
        time.sleep(0.02)
EOF
sleep 4; cat /tmp/hold.out"); echo "$r"
echo "$r" | grep -q '^first ok after'; check $? "after B's restart new requests work again"
[ "$(echo "$r" | sed -n "s|^final path=$F sequence=\\([^ ]*\\) .*|\\1|p")" = "ok,ENOTCONN" ]; check $? "the stateful handle stays failed"
echo "$r" | sed -n "s|^final path=$S sequence=\\([^ ]*\\) .*|\\1|p" | grep -qE '^ok,.*,ok$'; check $? "the stateless handle works again"
after=$(pids_b); echo "B system processes before: $before"; echo "B system processes after:  $after"
[ "$before" = "$after" ]; check $? "no other process on B was affected (same pids)"

echo "== 4. tetherd restart on A while a client is blocked in a remote read"
lpid=$(tb "sudo -n pidin -F '%a %N' | grep tetherd | head -1 | tr -s ' '"); echo "B listener: $lpid"
r=$(ta "cd spike && (python3 tests/timed.py open-read $NET/dev/spike_slow > /tmp/blk.out 2>&1 &); sleep 1
        sudo -n slay -9 -f -Q tetherd; sleep 1.2; cat /tmp/blk.out; ls $NET 2>&1; pidin -F '%N' | grep -c sshd"); echo "$r"
echo "$r" | grep -qE 'open-read .*: EBADF .* in [0-9.]+ ms'; check $? "the blocked client returns with an error (EBADF) when A's tetherd dies, no hang"
echo "$r" | grep -q 'No such file or directory'; check $? "/net/qnxqemu-b disappears with the proxy"
start_a /tmp/policy-w32.yaml; check $? "A's tetherd restarts and the link comes up"
ta 'grep "link up" /tmp/tetherd.log | tail -1'
r=$(ta "python3 tether/tests/tt.py time-open $F"); echo "$r"; echo "$r" | grep -q '^ok'; check $? "requests work after A's restart"
tb 'grep -E "session ended|authenticated from" /tmp/tetherd.log | tail -3'
[ "$(tb "sudo -n pidin -F '%a %N' | grep tetherd | head -1 | tr -s ' '")" = "$lpid" ]; check $? "B's listener kept running (same pid)"
sleep 3.5   # the slow device finishes the abandoned read
n=$(tb "sudo -n pidin -F '%N' | grep -c tetherd"); echo "tetherd processes on B: $n"
[ "$n" = 2 ]; check $? "B has only its listener and the one new session (old session gone)"
[ "$(status_field in_flight)" = 0 ] && [ "$(status_field open_handles)" = 0 ]; check $? "no request or handle left on A"
ta 'rm -f /tmp/policy-w32.yaml /tmp/policy-w32-8s.yaml /tmp/policy-8s.yaml /tmp/cut.pf /tmp/hold.out /tmp/blk.out'
tb 'rm -f /tmp/policy-b-8s.yaml'
tether_stop

echo "== 5. why section 1 uses an 8 s deadline: QNX's pipe manager alone, no Tether (observed, not a check)"
# 32 threads block in open() of a fresh FIFO on B; then each is interrupted with SIGUSR2 and at once a new
# thread opens the FIFO (interleave: what Tether's deadline plus its request window do), or all are
# released by a writer. Results per batch; EBUSY in batch 2 is the pipe manager's answer.
for m in interleave writer; do
    tb "rm -f /data/share/xf; mkfifo /data/share/xf; echo \"mode=$m\"; tether/tests/fifo-busy /data/share/xf 32 $m; rm -f /data/share/xf"
done
tb 'sudo -n pidin -F "%a %N %J %B" | grep -c "fifo-busy"' | sed 's/^/fifo-busy processes left on B: /'
finish
