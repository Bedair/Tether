#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# M0.3 checks, run ON THE TARGET from ~/spike with the loopback proxy at /net/local (2 s deadline).
# Client unblocks (TimerTimeout, signals, client death) on held requests, then leak checks.
cd "$(dirname "$0")/.." 2>/dev/null || cd ~/spike
P=/net/local
H=$(pwd)
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails+1)); fi; }
ms_of() { sed -n 's/.*elapsed_ms=\([0-9]*\).*/\1/p' "$1"; }
stats() { kill -USR1 $(pidin -F "%a %N" | awk '$2=="proxy"{print $1}'); sleep 0.3; tail -2 proxy.log | sed 's/^\[proxy [0-9]*\] //'; }

echo "== 1. TimerTimeout(500 ms) on a held read (slow device, 3 s per read)"
./demo_client $P/dev/spike_slow timeout-read 500 | tee /tmp/m03_1
grep -qE "errno=(4|260) " /tmp/m03_1 && [ "$(ms_of /tmp/m03_1)" -lt 600 ]; check $? "returns EINTR/ETIMEDOUT within 600 ms"
sleep 3.2   # the slow device is single-threaded: let it finish the abandoned read

echo "== 2. SIGALRM after 500 ms on a held read"
./demo_client $P/dev/spike_slow signal-read 500 | tee /tmp/m03_2
grep -q "errno=4 " /tmp/m03_2 && [ "$(ms_of /tmp/m03_2)" -lt 600 ]; check $? "returns EINTR within 600 ms"
sleep 3.2

echo "== 3. for comparison, the same on the device directly (it does not honour unblocks while busy)"
./demo_client /dev/spike_slow timeout-read 500

echo "== 4. the proxy then serves new requests"
cat $P/dev/spike_demo; check $? "cat through the proxy after the unblocks"

echo "== 5. SIGALRM during a held open (FIFO with no writer)"
rm -f fifo; mkfifo fifo
./demo_client $P$H/fifo signal-open 500 | tee /tmp/m03_5
grep -q "errno=4 " /tmp/m03_5 && [ "$(ms_of /tmp/m03_5)" -lt 600 ]; check $? "open returns EINTR within 600 ms"
echo "worker still blocked in open() of the FIFO (expected, see M0_RESULT):"; stats
echo released > fifo &   # a writer lets the worker's open() complete; the proxy must close the late handle
sleep 0.5; kill $! 2>/dev/null
stats | tee /tmp/m03_5s
grep -q "open handles=0" /tmp/m03_5s; check $? "late open result was closed (no handle leak)"

echo "== 6. 30 held reads on a FIFO interrupted by TimerTimeout(300 ms), 10 at a time"
rm -f fifo2; mkfifo fifo2
sleep 100 > fifo2 & holder=$!      # a writer that never writes: reads block
okc=0; round=0
while [ $round -lt 3 ]; do
  i=0; while [ $i -lt 10 ]; do ./demo_client $P$H/fifo2 timeout-read 300 > /tmp/m03_6_$round$i & i=$((i+1)); done; wait_list=""
  sleep 1
  i=0; while [ $i -lt 10 ]; do grep -qE "errno=(4|260) " /tmp/m03_6_$round$i && [ "$(ms_of /tmp/m03_6_$round$i)" -lt 400 ] && okc=$((okc+1)); i=$((i+1)); done
  round=$((round+1))
done
echo "interrupted within 400 ms: $okc/30"; [ $okc = 30 ]; check $? "30 held FIFO reads interrupted cleanly"
sleep 2.5   # workers are released by their own 2 s TimerTimeout on the FIFO read
kill $holder 2>/dev/null

echo "== 7. client killed while its request is held"
./demo_client $P/dev/spike_slow read > /dev/null & cp=$!
sleep 0.5; kill -9 $cp; wait $cp 2>/dev/null; echo "client $cp killed"
sleep 3.2

echo "== 8. combined messages and open+fstat after all this"
a=$(ls -l /dev/zero); b=$(ls -l $P/dev/zero | sed "s|$P||"); [ "$a" = "$b" ]; check $? "ls -l (combined open+stat) still matches"
./demo_client $P/dev/spike_demo fstat | tee /tmp/m03_8; ./demo_client /dev/spike_demo fstat
grep -q "mode=20666" /tmp/m03_8; check $? "open + fstat through the proxy"

echo "== 9. leak check"
stats | tee /tmp/m03_9
grep -q "live_ocbs=0 jobs_in_use=0" /tmp/m03_9; check $? "no live OCBs or jobs"
grep -q "open handles=0" /tmp/m03_9; check $? "no backend handles"
pidin -F "%a %N %J" | awk '$2=="proxy"' | head -1
echo "proxy threads: $(pidin -p proxy | grep -c proxy)"
rm -f fifo fifo2
echo "== result: $fails failure(s)"
exit $fails
