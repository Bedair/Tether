#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M4.3 audit log via slog2 and a file; tether audit --tail.
#   1. Every request is one audit record in B's file: time, peer, operation, path, result, duration.
#   2. The same records are in slog2 (buffer set "tetherd", buffer "audit"), denials at WARNING; the
#      exporter's workers (forked, running as the mapped user) and A's proxy log to slog2 as well.
#   3. tether audit --tail N / --denied / --peer / --follow on the node.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
T=/data/tether/bin/tether
DC=/data/tether/bin/demo-client
tb 'sudo -n sh -c ": > /data/tether/audit.log"; sudo -n slog2info -c -b tetherd >/dev/null 2>&1; true'
ta 'sudo -n slog2info -c -b tetherd >/dev/null 2>&1; true'
tether_start >/dev/null
tb "sudo -n sh -c 'nohup timeout 8 $T audit -c $POLICY --follow --peer qnxqemu-a > /tmp/follow.out 2>&1 &'"
sleep 0.5

echo "== 1. requests from A: one allowed read, a denied path, a denied devctl (demo-client also asks a generic devctl first)"
ta "cat $NET/data/share/hello.txt; cat $NET/etc/passwd 2>&1; $DC $NET/dev/demo_sensor calibrate 1"
sleep 0.5
tb 'ls -l /data/tether/audit.log; sudo -n cat /data/tether/audit.log' | tee "$SCRATCH/file"
grep -qE '^-rw-r----- .* tether +tether .*/data/tether/audit.log' "$SCRATCH/file"; check $? "the audit file is mode 0640, owned by the tetherd user"
grep -qE '^20[0-9-]{8}T[0-9:.]{12}Z peer=qnxqemu-a op=open path=/data/share/hello.txt result=ok dur_us=[0-9]+$' "$SCRATCH/file"
check $? "an allowed open is recorded with time, peer, operation, path, result and duration"
grep -qE 'peer=qnxqemu-a op=p?read path=/data/share/hello.txt result=ok dur_us=[0-9]+' "$SCRATCH/file"; check $? "...and so is the read (op=pread for a regular file since M9.2 read-ahead)"
grep -q 'peer=qnxqemu-a op=open path=/etc/passwd result=DENIED:Permission denied .*not exported' "$SCRATCH/file"; check $? "the denied path is recorded with the reason"
grep -q 'op=devctl path=/dev/demo_sensor result=DENIED:Permission denied .*not in devctl_allow' "$SCRATCH/file"; check $? "the denied devctl is recorded with the reason"
grep -q 'peer=qnxqemu-a op=connect path=- result=ok' "$SCRATCH/file"; check $? "the authenticated connection is recorded"

echo "== 2. slog2 on B (buffer set tetherd) and on A"
tb 'sudo -n slog2info -S -b tetherd' | tee "$SCRATCH/slog-b" | tail -12
grep -q 'tetherd.*audit.*SLOG2_INFO.*peer=qnxqemu-a op=open path=/data/share/hello.txt result=ok' "$SCRATCH/slog-b"
check $? "allowed requests are in B's slog2 audit buffer (INFO)"
grep -q 'tetherd.*audit.*SLOG2_WARNING.*path=/etc/passwd result=DENIED' "$SCRATCH/slog-b" &&
    grep -q 'tetherd.*audit.*SLOG2_WARNING.*not in devctl_allow' "$SCRATCH/slog-b"
check $? "denials are in B's slog2 audit buffer at WARNING"
grep -q 'tetherd.*log.*tetherd-exporter\[qnxqemu-a\]: peer qnxqemu-a: serving as user tether_a' "$SCRATCH/slog-b"
check $? "the forked worker (running as tether_a) logs to its own slog2 buffer set"
grep -q 'tetherd.*log.*exporter listening on' "$SCRATCH/slog-b"; check $? "the listener logs to slog2"
ta 'sudo -n slog2info -S -b tetherd' | tee "$SCRATCH/slog-a" | tail -3
grep -q 'tetherd.*log.*SLOG2_INFO.*/net/qnxqemu-b: link up to qnxqemu-b' "$SCRATCH/slog-a"; check $? "A's proxy logs to slog2"
n_file=$(tb 'sudo -n grep -c . /data/tether/audit.log'); n_slog=$(grep -cE 'tetherd\.[0-9]+ +audit\*? ' "$SCRATCH/slog-b")
echo "records: file=$n_file slog2=$n_slog"
[ "$n_file" -gt 0 ] && [ "$n_file" = "$n_slog" ]; check $? "slog2 holds every record of the audit file"

echo "== 3. tether audit on B"
tb "sudo -n $T audit -c $POLICY --tail 3" | tee "$SCRATCH/t3"
[ "$(grep -c . "$SCRATCH/t3")" = 3 ] && [ "$(tail -1 "$SCRATCH/t3")" = "$(tb 'sudo -n tail -1 /data/tether/audit.log')" ]
check $? "tether audit --tail 3 prints the last three records"
tb "sudo -n $T audit -c $POLICY --denied" | tee "$SCRATCH/den"
n_den=$(tb 'sudo -n grep -c "result=DENIED:" /data/tether/audit.log')
[ "$(grep -c . "$SCRATCH/den")" = "$n_den" ] && [ "$n_den" -ge 2 ] && ! grep -qv 'result=DENIED:' "$SCRATCH/den"
check $? "tether audit --denied prints exactly the $n_den denials of the file"
r=$(tb "sudo -n cat $POLICY > /tmp/pol-copy.yaml; $T audit -c /tmp/pol-copy.yaml 2>&1; echo exit=\$?; rm -f /tmp/pol-copy.yaml"); echo "$r"
echo "$r" | grep -q 'cannot read /data/tether/audit.log: Permission denied' && echo "$r" | grep -q 'fix:' && echo "$r" | grep -q 'exit=1'
check $? "an unprivileged user (qnxuser) cannot read the 0640 audit file and is told how to fix it"
sleep 0.3
ta "cat $NET/data/share/sub/nested.txt" >/dev/null
sleep 8
tb 'cat /tmp/follow.out' | tee "$SCRATCH/fol"
grep -q 'path=/data/share/hello.txt' "$SCRATCH/fol" && grep -q 'path=/data/share/sub/nested.txt result=ok' "$SCRATCH/fol"
check $? "tether audit --follow --peer qnxqemu-a printed the records as they were written"
tb 'sudo -n rm -f /tmp/follow.out'
tether_stop
finish
