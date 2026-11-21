#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M0.5 checks, run ON THE HOST. Node A: proxy at /net/b (TCP to B, 2 s deadline). Node B: exporter + demo_dev.
# Covers remote access with unchanged tools, round-trip time, a network cut on B, and an exporter kill.
# All timings: QEMU on WSL2, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
source "$here/scripts/qnxenv.sh"
SP=${SCRATCH:-/tmp}
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails+1)); fi; }
ms_of() { sed -n 's/.* in \([0-9]*\)\.[0-9]* ms.*/\1/p'; }
proxy_stats() { ta 'cd spike; kill -USR1 $(pidin -F "%a %N" | awk "\$2==\"proxy\"{print \$1}"); sleep 0.3; tail -2 proxy_b.log | sed "s/^\[proxy [0-9]*\] //"'; }

echo "== setup: A=$TA_IP B=$TB_IP"
tb 'sudo -n hostname qnxqemu-b; cd spike; echo "this file lives on $(hostname)" > ~/node.txt
    sudo -n sh -c "nohup ./demo_dev > demo.log 2>&1 &"; sudo -n sh -c "nohup ./exporter -u 1000 > exporter.log 2>&1 &"; sleep 0.5; cat exporter.log'
ta "cd spike; sudo -n sh -c 'nohup ./demo_dev > demo.log 2>&1 &'
    sudo -n sh -c 'nohup ./proxy -m /net/b -R $TB_IP:7755 -d 2000 -u 1000 > proxy_b.log 2>&1 &'; sleep 0.5; cat proxy_b.log"
ta 'uname -a'; tb 'uname -a'

echo "== 1. node A reads node B's files and devices with unchanged tools"
out=$(ta 'cat /net/b/data/home/qnxuser/node.txt'); echo "$out"
[ "$out" = "this file lives on qnxqemu-b" ]; check $? "cat of a file that exists only on B"
diff <(tb 'ls /dev') <(ta 'ls /net/b/dev'); check $? "ls /net/b/dev on A equals ls /dev on B ($(tb 'ls /dev | wc -l' | tr -d ' ') entries)"
a=$(tb 'ls -l /dev/zero /data/home/qnxuser/node.txt'); b=$(ta 'ls -l /net/b/dev/zero /net/b/data/home/qnxuser/node.txt' | sed 's|/net/b||'); echo "$b"
[ "$a" = "$b" ]; check $? "ls -l (combined open+stat) matches B"
ta 'head -c 16 /net/b/dev/zero | od -An -tx1'
[ "$(ta 'head -c 16 /net/b/dev/zero | wc -c' | tr -d ' ')" = 16 ]; check $? "head -c 16 /net/b/dev/zero"
ta 'cd spike; ./demo_client /net/b/dev/spike_demo echo across-nodes' | tee $SP/m05_e
grep -q "got='ACROSS-NODES' ret_val=12" $SP/m05_e; check $? "devctl (DIOTF) across nodes"
ta 'cd spike; ./demo_client /net/b/dev/spike_demo rate 77; ./demo_client /dev/spike_demo rate 10' >/dev/null
r_b=$(tb 'cd spike; ./demo_client /dev/spike_demo stats'); r_a=$(ta 'cd spike; ./demo_client /dev/spike_demo stats'); echo "B: $r_b"; echo "A: $r_a"
echo "$r_b" | grep -q rate_hz=77 && echo "$r_a" | grep -q rate_hz=10; check $? "devctl through /net/b changed B's device, not A's"
ta 'cat /net/b/dev/spike_demo'; check $? "cat /net/b/dev/spike_demo"
n=$(ta 'dd if=/net/b/dev/zero bs=65536 count=64 2>/dev/null | wc -c' | tr -d ' '); echo "dd: $n bytes"
[ "$n" = 4194304 ]; check $? "dd 4 MiB from B"

echo "== 2. round-trip time (QEMU, not representative)"
ta "ping -c 5 $TB_IP | tail -1"
ta 'cd spike; ./demo_client /dev/spike_demo rtt 500; ./demo_client /net/b/dev/spike_demo rtt 500' | tee $SP/m05_rtt
ta 'cd spike; python3 -c "
import os,time
t=time.monotonic(); fd=os.open(\"/net/b/dev/zero\",os.O_RDONLY); n=0
while n < 16*1048576: n+=len(os.read(fd,65536))
os.close(fd); d=time.monotonic()-t; print(\"throughput /net/b/dev/zero 64 KiB reads: %.1f MiB/s (%d bytes in %.2f s)\" % (n/1048576/d, n, d))"'

echo "== 3. network cut on B for 8 s"
(ta 'cd spike; python3 tests/timed.py hold /net/b/dev/spike_demo 30' > $SP/m05_hold 2>&1 &)
sleep 1.5
timeout 5 ssh $SSH_OPTS qnxuser@$TB_IP 'sudo -n sh -c "nohup sh -c \"ifconfig vtnet0 down; sleep 8; ifconfig vtnet0 up\" >/dev/null 2>&1 &"'
echo "cut at $(date +%T.%N | cut -c1-12)"
sleep 1
ta 'cd spike; python3 tests/timed.py open-read /net/b/dev/spike_demo' | tee $SP/m05_cut
grep -q ETIMEDOUT $SP/m05_cut && [ "$(ms_of < $SP/m05_cut)" -le 2100 ]; check $? "new open during the cut fails with ETIMEDOUT within the 2 s deadline (+100 ms)"
ta 'ls /net/b/dev > /dev/null; echo "ls exit status $?"'
sleep 7
echo "network back at about $(date +%T)"
t0=$(date +%s.%N); first=""
for i in $(seq 1 40); do
  r=$(ta 'cd spike; python3 tests/timed.py open-read /net/b/dev/spike_demo')
  if echo "$r" | grep -q " ok "; then first=$(echo "$(date +%s.%N) - $t0" | bc); break; fi; sleep 0.5
done
echo "first successful open after the link returned: ${first:-never} s later (TCP retransmission back-off; M5 adds heartbeats and reconnect)"
[ -n "$first" ]; check $? "requests succeed again after the link returns (same TCP connection)"
sleep 1; cat $SP/m05_hold
grep -q "ETIMEDOUT (20[0-9][0-9]" $SP/m05_hold; check $? "held fd reads during the cut fail with ETIMEDOUT at about 2 s"

echo "== 4. exporter killed on B (peer process dies, TCP reset)"
(ta 'cd spike; python3 tests/timed.py hold /net/b/dev/spike_demo 8' > $SP/m05_hold2 2>&1 &)
sleep 1.5
tb 'sudo -n slay -f exporter'; echo "exporter killed"
sleep 1
ta 'cd spike; python3 tests/timed.py open-read /net/b/dev/spike_demo' | tee $SP/m05_k
grep -qE "EHOSTDOWN|ENOTCONN" $SP/m05_k && [ "$(ms_of < $SP/m05_k)" -le 2100 ]; check $? "new open with the exporter down fails fast with EHOSTDOWN"
tb 'cd spike; sudo -n sh -c "nohup ./exporter -u 1000 >> exporter.log 2>&1 &"'; sleep 1; echo "exporter restarted"
ta 'cd spike; python3 tests/timed.py open-read /net/b/dev/spike_demo' | tee $SP/m05_r
grep -q " ok " $SP/m05_r; check $? "after the exporter restarts, a new open reconnects and works"
sleep 6; cat $SP/m05_hold2
grep -q ENOTCONN $SP/m05_hold2 && ! sed -n '/ENOTCONN/,$p' $SP/m05_hold2 | grep -q ": ok"; check $? "a handle opened before the reset fails with ENOTCONN and stays failed after reconnect"

echo "== 5. proxy state after the tests"
sleep 2.5; proxy_stats | tee $SP/m05_s
grep -q "live_ocbs=0 jobs_in_use=0" $SP/m05_s; check $? "no OCB or job leaks on A"
tb 'tail -4 spike/exporter.log'
echo "== result: $fails failure(s)"
exit $fails
