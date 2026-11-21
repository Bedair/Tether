#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M3.1 proxy: directory attach per peer, v1 operations, combined messages, deferred replies, deadlines,
# non-root start with only the path-space ability, error semantics (client timeout/signal -> EINTR,
# Tether's deadline -> ETIMEDOUT). Timings: QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -3
ms_of() { sed -n 's/.*elapsed_ms=\([0-9]*\).*/\1/p; s/.* in \([0-9]*\)\.[0-9]* ms.*/\1/p' | head -1; }

echo "== 1. start: A's proxy runs non-root with only PROCMGR_AID_PATHSPACE added"
tether_start
u=$(ta "sudo -n pidin -p tetherd -F '%U' | tail -1" | tr -d ' ')
echo "tetherd on A runs as uid $u"
[ "$u" = 900 ]; check $? "tetherd on A runs as uid 900 (tether), not root"
ta 'sudo -n pidin -p tetherd -F "%a %N %U"; ls -ld /net/qnxqemu-b'
out=$(ta "sudo -n on -u tether $TETHERD -c $POLICY 2>&1; echo exit=\$?" | tail -2); echo "$out"
echo "$out" | grep -q 'path-space ability' && echo "$out" | grep -q 'fix:' && echo "$out" | grep -q 'exit=1'
check $? "without the ability tetherd exits 1 and names the fix"

echo "== 2. directory attach, synthetic folders, unchanged tools"
ta "ls $NET; ls $NET/dev"
[ "$(ta "ls $NET" | tr '\n' ' ')" = "data dev " ]; check $? "ls /net/qnxqemu-b shows only folders that lead to exports"
ta "ls $NET/dev" | grep -qx zero && ! ta "ls $NET/dev" | grep -qx ser1; check $? "ls of /dev lists exported devices only (no ser1)"
[ "$(ta "cat $NET/data/share/hello.txt")" = "hello from node B" ]; check $? "cat of a file that exists only on B"
hb=$(tb 'openssl dgst -sha256 -r /data/share/big.bin' | cut -d' ' -f1)
ha=$(ta "dd if=$NET/data/share/big.bin bs=65536 2>/dev/null | openssl dgst -sha256 -r" | cut -d' ' -f1)
echo "sha256 B=$hb via A=$ha"
[ -n "$hb" ] && [ "$hb" = "$ha" ]; check $? "dd of a 4 MiB file through /net matches B's sha256 (64 KiB reads)"
[ "$(ta "head -c 16 $NET/dev/zero | od -An -tx1" | tr -d ' ')" = 00000000000000000000000000000000 ]; check $? "head -c 16 of /dev/zero"
[ "$(ta "dd if=$NET/data/share/hello.txt bs=1 skip=6 count=4 2>/dev/null")" = from ]; check $? "lseek (dd skip=6)"
b=$(tb 'ls -l /data/share/hello.txt /data/share/big.bin /dev/zero /dev/null')
a=$(ta "ls -l $NET/data/share/hello.txt $NET/data/share/big.bin $NET/dev/zero $NET/dev/null" | sed "s|$NET||")
echo "$a"
[ "$a" = "$b" ]; check $? "ls -l (combined open+stat) is identical to B's"
ta "test -f $NET/data/share/hello.txt && test -d $NET/data/share/sub && test ! -e $NET/data/share/none"; check $? "stat(path) via the combo callout (test -f/-d/-e)"
ta "echo written-from-A > $NET/data/share/from_a.txt"
o=$(tb 'ls -l /data/share/from_a.txt | awk "{print \$3}"; cat /data/share/from_a.txt'); echo "$o"
[ "$o" = "tether_a
written-from-A" ]; check $? "write creates the file on B, owned by the mapped user tether_a"
ta "cd spike && ./demo_client $NET/dev/spike_demo echo across" | tee "$SCRATCH/e"
grep -q "got='ACROSS' ret_val=6" "$SCRATCH/e"; check $? "devctl round trip (DIOTF) across nodes"
ta "cd spike && ./demo_client $NET/dev/spike_demo fstat" | tee "$SCRATCH/f"
grep -q 'fstat: mode=20666' "$SCRATCH/f"; check $? "fstat on an open remote device"

echo "== 3. deadlines and unblocks (QEMU, not representative)"
ta "cd spike && python3 tests/timed.py open-read $NET/dev/spike_slow" | tee "$SCRATCH/d1"
m=$(ms_of <"$SCRATCH/d1"); grep -q ETIMEDOUT "$SCRATCH/d1" && [ "$m" -ge 1990 ] && [ "$m" -le 2150 ]
check $? "held read (device takes 5 s) -> ETIMEDOUT at Tether's 2 s deadline (${m} ms)"
sleep 3.2   # demo_dev is single-threaded: let it finish the abandoned read before the next test
ta "cd spike && ./demo_client $NET/dev/spike_slow timeout-read 500" | tee "$SCRATCH/d2"
m=$(ms_of <"$SCRATCH/d2"); grep -q 'errno=4 ' "$SCRATCH/d2" && [ "$m" -lt 600 ]; check $? "client TimerTimeout(500 ms) on a held read -> EINTR (${m} ms)"
sleep 4.7
ta "cd spike && ./demo_client $NET/dev/spike_slow signal-read 500" | tee "$SCRATCH/d3"
m=$(ms_of <"$SCRATCH/d3"); grep -q 'errno=4 ' "$SCRATCH/d3" && [ "$m" -lt 600 ]; check $? "client SIGALRM after 500 ms on a held read -> EINTR (${m} ms)"
# TimerTimeout() bounds only open()'s first kernel call (path resolution by procnto, M0 lesson 5), so
# the client is answered by Tether's deadline instead: ETIMEDOUT at 2 s, never a hang.
ta "cd spike && ./demo_client $NET/data/share/fifo timeout-open 500" | tee "$SCRATCH/d4"
m=$(ms_of <"$SCRATCH/d4"); grep -q 'errno=260 ' "$SCRATCH/d4" && [ "$m" -ge 1990 ] && [ "$m" -le 2150 ]
check $? "client TimerTimeout on a held open (FIFO) cannot fire after path resolution: Tether answers ETIMEDOUT at 2 s (${m} ms)"
ta "cd spike && ./demo_client $NET/data/share/fifo signal-open 500" | tee "$SCRATCH/d5"
m=$(ms_of <"$SCRATCH/d5"); grep -q 'errno=4 ' "$SCRATCH/d5" && [ "$m" -lt 600 ]; check $? "client SIGALRM on a held open -> EINTR (${m} ms)"
ta "cd spike && python3 tests/timed.py open-read $NET/data/share/fifo" | tee "$SCRATCH/d6"
m=$(ms_of <"$SCRATCH/d6"); grep -q ETIMEDOUT "$SCRATCH/d6" && [ "$m" -ge 1990 ] && [ "$m" -le 2150 ]
check $? "held open (FIFO) -> ETIMEDOUT at the deadline (${m} ms)"
ta "cd spike && python3 tests/timed.py open-read $NET/data/share/hello.txt" | tee "$SCRATCH/d7"
grep -q ' ok ' "$SCRATCH/d7"; check $? "the proxy serves new requests after the timeouts"

echo "== 4. 20 concurrent clients"
ta "i=0; while [ \$i -lt 20 ]; do cat $NET/data/share/hello.txt > /tmp/c\$i.out & i=\$((i+1)); done; wait
    n=0; for f in /tmp/c*.out; do grep -q 'hello from node B' \$f && n=\$((n+1)); done; rm -f /tmp/c*.out; echo ok=\$n" | tee "$SCRATCH/c"
grep -q 'ok=20' "$SCRATCH/c"; check $? "20 concurrent cat clients all get the data"

echo "== 5. no leaks; status and audit"
sleep 3.5   # the slow device finishes the abandoned reads; late results are dropped
ta "cat $NET/.status"
[ "$(status_field in_flight)" = 0 ]; check $? "no request left in flight on A"
[ "$(status_field open_handles)" = 0 ]; check $? "no open handle (OCB) left on A"
[ "$(status_field state)" = up ] && [ "$(status_field link_losses)" = 0 ]; check $? "link stayed up the whole time"
tb 'sudo -n tail -3 /data/tether/audit.log'
tb 'sudo -n grep -c "op=open path=/data/share/hello.txt result=ok" /data/tether/audit.log' | grep -qv '^0$'; check $? "B's audit log records the opens"
tether_stop
finish
