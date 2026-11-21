#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# M0.2 checks, run ON THE TARGET from ~/spike with the loopback proxy at /net/local
# (scripts/spike_start_a.sh). Prints each check and PASS/FAIL; exit status = number of failures.
cd "$(dirname "$0")/.." 2>/dev/null || cd ~/spike
P=/net/local
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails+1)); fi; }
now_ms() { python3 -c 'import time; print(int(time.monotonic()*1000))'; }

echo "== proxy process (uid after privilege drop)"
pidin -F "%a %N %U" | grep -E "proxy|demo_dev"

echo "== 1. ls $P/dev equals ls /dev"
ls /dev > /tmp/m02_a; ls $P/dev > /tmp/m02_b; wc -l < /tmp/m02_b
diff /tmp/m02_a /tmp/m02_b; check $? "ls $P/dev lists the same $(wc -l < /tmp/m02_a | tr -d ' ') entries as ls /dev"

echo "== 2. head -c 16 $P/dev/zero | od"
out=$(head -c 16 $P/dev/zero | od -An -tx1 | tr -s ' '); echo "$out"
[ "$(head -c 16 $P/dev/zero | wc -c | tr -d ' ')" = 16 ] && [ "$out" = " 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00" ]
check $? "16 zero bytes"

echo "== 3. combined message: ls -l (open/stat) through the proxy"
a=$(ls -l /dev/zero); b=$(ls -l $P/dev/zero | sed "s|$P||"); echo "$a"; echo "$b"
[ "$a" = "$b" ]; check $? "ls -l $P/dev/zero matches ls -l /dev/zero"
a=$(ls -ln $(pwd)/proxy); b=$(ls -ln $P$(pwd)/proxy | sed "s|$P||"); echo "$a"; echo "$b"
[ "$a" = "$b" ]; check $? "ls -l of a regular file matches"

echo "== 4. devctl round trips on the demo device"
./demo_client $P/dev/spike_demo echo hello-qnx | tee /tmp/m02_e
grep -q "got='HELLO-QNX' ret_val=9" /tmp/m02_e; check $? "DIOTF devctl (echo) returns transformed data and ret_val"
./demo_client $P/dev/spike_demo rate 25; check $? "DIOT devctl (set rate)"
./demo_client $P/dev/spike_demo stats | tee /tmp/m02_s
grep -q "rate_hz=25" /tmp/m02_s; check $? "DIOF devctl (stats) sees the rate set through the proxy"
./demo_client /dev/spike_demo stats | grep -q "rate_hz=25"; check $? "direct access agrees"
./demo_client $P/dev/spike_demo bigdevctl | tee /tmp/m02_big
grep -q "Arg list too long" /tmp/m02_big; check $? "devctl over 16 KB refused (E2BIG)"

echo "== 5. unchanged tools: cat, dd, write"
cat $P/dev/spike_demo; check $? "cat $P/dev/spike_demo"
n=$(dd if=$P/dev/zero bs=65536 count=16 2>/dev/null | wc -c | tr -d ' '); echo "dd read $n bytes"
[ "$n" = 1048576 ]; check $? "dd 1 MiB in 64 KiB reads"
echo "written through the proxy $$" > $P$(pwd)/m02_write.txt
grep -q "written through the proxy $$" m02_write.txt; check $? "write through the proxy lands in the local file"
rm -f m02_write.txt

echo "== 6. 20 concurrent cat clients"
i=0; while [ $i -lt 20 ]; do (cat $P/dev/spike_demo > /tmp/m02_c$i 2>&1; echo $? > /tmp/m02_r$i) & i=$((i+1)); done; wait
ok=0; i=0; while [ $i -lt 20 ]; do [ "$(cat /tmp/m02_r$i)" = 0 ] && grep -q reading= /tmp/m02_c$i && ok=$((ok+1)); i=$((i+1)); done
echo "completed ok: $ok/20"; [ $ok = 20 ]; check $? "20 concurrent cat clients all complete"

echo "== 7. a slow request does not block a fast one"
t0=$(now_ms); cat $P/dev/spike_slow > /tmp/m02_slow 2>&1 & sp=$!
sleep 0.2
t1=$(now_ms); cat $P/dev/spike_demo > /dev/null; t2=$(now_ms)
fast=$((t2-t1)); echo "fast cat took ${fast} ms (includes ~2 python3 timer startups) while the slow read (3 s device, 2 s deadline) is held"
wait $sp; t3=$(now_ms); echo "slow cat finished after $((t3-t0)) ms: $(cat /tmp/m02_slow)"
[ $fast -lt 500 ]; check $? "fast request served in ${fast} ms (< 500 ms)"
grep -q "timed out" /tmp/m02_slow; check $? "slow request answered at the 2 s deadline with ETIMEDOUT"

echo "== 8. no leaks after the tests"
sleep 3.5   # let the held worker finish its 3 s read
kill -USR1 $(pidin -F "%a %N" | awk '$2=="proxy"{print $1}'); sleep 0.3
tail -2 proxy.log
tail -2 proxy.log | grep -q "live_ocbs=0 jobs_in_use=0"; check $? "no live OCBs or jobs left"
tail -1 proxy.log | grep -q "open handles=0"; check $? "no backend handles left"

echo "== result: $fails failure(s)"
exit $fails
