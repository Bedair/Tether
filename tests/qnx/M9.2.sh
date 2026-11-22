#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M9.2 pipelined reads: read-ahead with positional reads (PREAD), only on regular files opened read-only.
#   1. Content: sequential reads of B's 4 MiB file through /net at several block sizes give B's bytes, with
#      no short read before the end for reads up to 64 KiB; random lseek (SET/CUR/END) + read sequences
#      give exactly what the same sequence gives on B's local file.
#   2. Read-ahead is used: B's audit shows PREAD requests for the file, and fewer requests than reads.
#   3. Devices are never read ahead: every read of the demo sensor returns the next reading (consecutive
#      seq numbers), B audits exactly one read per client read and no PREAD; same for /dev/zero.
#   4. A file that grows is read on after the end was seen (same handle).
#   5. A stateful handle (/data/share) fails with ENOTCONN after B's tetherd restarts (read-ahead keeps no
#      stale data alive), and nothing stays in flight on A.
#   6. tetherd -R: no PREAD at all, same content.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
R=tether/tests/ra_check.py
F=/data/share/big.bin
AUD=/data/tether/audit.log
audit_clear() { tb "sudo -n sh -c ': > $AUD'"; }
audit_count() { tb "sudo -n grep -c -- '$1' $AUD" | tr -d ' '; }

tether_start
audit_clear
# 1. content
want=$(tb "python3 $R seq 65536 $F" | sed 's/.*sha256=//')
for bs in 100 4096 5000 65536; do
    out=$(ta "python3 $R seq $bs $NET$F"); echo "A /net: $out"
    [ "${out##*sha256=}" = "$want" ] && grep -q 'bytes=4194304 short_reads_before_end=0 ' <<< "$out"
    check $? "sequential reads of 4 MiB, bs=$bs: B's bytes, no short read before the end"
done
for bs in 100000 1048576; do
    out=$(ta "python3 $R seq $bs $NET$F"); echo "A /net: $out"
    [ "${out##*sha256=}" = "$want" ]; check $? "sequential reads, bs=$bs (over 64 KiB per read: short reads allowed, LIMITATIONS.md): B's bytes"
done
for seed in 1 2 3; do
    b=$(tb "python3 $R ranges $seed 300 $F"); a=$(ta "python3 $R ranges $seed 300 $NET$F")
    echo "B local: $b"; echo "A /net:  $a"
    [ -n "$a" ] && [ "$a" = "$b" ]; check $? "300 random lseek+read steps (seed $seed) give the same positions and bytes as on B"
done
[ "$(ta "wc -c < $NET$F" | tr -d ' ')" = 4194304 ]; check $? "wc -c (stat and reads) unchanged"
# 2. read-ahead used
audit_clear
ta "python3 $R seq 4096 $NET$F" > /dev/null
npre=$(audit_count "op=pread path=$F result=ok"); nread=$(audit_count "op=read path=$F")
echo "B audit for one 4 MiB read in 4 KiB blocks (1024 reads): pread=$npre read=$nread"
[ "${npre:-0}" -ge 60 ] && [ "${npre:-0}" -le 80 ] && [ "${nread:-0}" = 0 ]
check $? "1024 reads of 4 KiB need 60-80 requests of 64 KiB (read-ahead), no plain read"
# 3. devices
audit_clear
s0=$(tb '/data/tether/bin/demo-client /dev/demo_sensor stats' | sed -n 's/.*reads=\([0-9]*\).*/\1/p')
out=$(ta "python3 $R device 20 $NET/dev/demo_sensor"); echo "A: $out"
s1=$(tb '/data/tether/bin/demo-client /dev/demo_sensor stats' | sed -n 's/.*reads=\([0-9]*\).*/\1/p')
grep -q 'consecutive=yes bytes_after_first_read=0$' <<< "$out"
check $? "20 opens of the demo sensor get 20 consecutive readings, then end of file (none taken ahead)"
echo "demo sensor's own read counter on B: $s0 -> $s1"
[ -n "$s0" ] && [ $((s1 - s0)) = 20 ]; check $? "the device itself produced exactly 20 readings for 20 client reads"
nr=$(audit_count "op=read path=/dev/demo_sensor"); np=$(audit_count "op=pread path=/dev/demo_sensor")
echo "B audit: read=$nr pread=$np"
[ "$nr" = 40 ] && [ "$np" = 0 ]; check $? "B served exactly the 40 client reads (20 readings + 20 end-of-file) and no PREAD"
ta "dd if=$NET/dev/zero bs=4096 count=100 2>/dev/null | wc -c" | tr -d ' ' > "$SCRATCH/z"
nz=$(audit_count "op=read path=/dev/zero"); npz=$(audit_count "op=pread path=/dev/zero")
[ "$(cat "$SCRATCH/z")" = 409600 ] && [ "$nz" = 100 ] && [ "$npz" = 0 ]
check $? "/dev/zero: 100 reads -> 100 device reads on B, no PREAD (got $nz, $npz)"
# 4. growing file
tb "sudo -n sh -c 'dd if=/dev/urandom of=/data/share/grow.bin bs=1000 count=200 2>/dev/null; chmod 0644 /data/share/grow.bin'"
ta "python3 $R grow $NET/data/share/grow.bin 3" > "$SCRATCH/g" &
sleep 1.5
tb "sudo -n sh -c 'dd if=/dev/urandom bs=1000 count=7 2>/dev/null >> /data/share/grow.bin'"
wait
cat "$SCRATCH/g"
grep -q '^grow before=200000$' "$SCRATCH/g" && grep -q '^grow after=7000$' "$SCRATCH/g"
check $? "a file that grows after its end was read: the same handle reads the 7000 new bytes"
# 5. stateful handle across a restart of B's tetherd; nothing left in flight
ta "rm -f /tmp/ra_check.ready; nohup python3 $R hold $NET$F 4 > /tmp/m92.out 2>&1 &"
ta 'i=0; while [ $i -lt 50 ] && [ ! -e /tmp/ra_check.ready ]; do sleep 0.1; i=$((i+1)); done; [ -e /tmp/ra_check.ready ]'
check $? "the reader holds a read-ahead handle on B's file"
tb "sudo -n slay -s SIGKILL -f -Q tetherd; sleep 0.5; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'"
wait_link_up 5
sleep 4
r=$(ta 'cat /tmp/m92.out; rm -f /tmp/m92.out /tmp/ra_check.ready'); echo "A: $r"
grep -q 'read after wait: ENOTCONN' <<< "$r"; check $? "a read-ahead handle on a stateful export fails with ENOTCONN after B's restart"
[ "$(status_field in_flight)" = 0 ]; check $? "nothing in flight on A afterwards"
# 6. read-ahead off
tether_start -R
audit_clear
out=$(ta "python3 $R seq 4096 $NET$F"); echo "A /net (-R): $out"
[ "${out##*sha256=}" = "$want" ]; check $? "tetherd -R: same bytes"
[ "$(audit_count "op=pread")" = 0 ] && [ "$(audit_count "op=read path=$F")" -ge 1024 ]
check $? "tetherd -R: no PREAD, one plain read per client read"
b=$(tb "python3 $R ranges 1 300 $F"); a=$(ta "python3 $R ranges 1 300 $NET$F")
[ -n "$a" ] && [ "$a" = "$b" ]; check $? "tetherd -R: the random lseek+read steps (seed 1) also match B (control)"
tb 'rm -f /data/share/grow.bin'
tether_stop
finish
