#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M0.7 checks, run ON THE HOST: the exporter's per-connection worker process on node B switches to an
# unprivileged mapped user, and B's normal permission checks then apply to requests from node A.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
source "$here/scripts/qnxenv.sh"
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails+1)); fi; }
try() { ta "cd spike; python3 tests/timed.py open-read $1" | sed 's/ in [0-9.]* ms//'; }

start_exporter() { # $1 = exporter options
  tb "sudo -n slay -f -Q exporter >/dev/null 2>&1; sleep 0.5; cd spike; sudo -n sh -c 'nohup ./exporter $1 > exporter.log 2>&1 &'; sleep 0.5; cat exporter.log"
  ta "sudo -n slay -f -Q proxy >/dev/null 2>&1; sleep 0.5; cd spike; sudo -n sh -c 'nohup ./proxy -m /net/b -R $TB_IP:7755 -u 1000 > proxy_b.log 2>&1 &'; sleep 0.5"
}

echo "== setup on B: three demo devices, mode 0600, owned by root, qnxuser (1000) and user1 (1001)"
tb 'sudo -n hostname qnxqemu-b; cd spike; for p in demo_dev; do sudo -n slay -f -Q $p; done; sleep 0.3
    sudo -n sh -c "nohup ./demo_dev -n spike_root -m 600 -o 0 > d0.log 2>&1 &"
    sudo -n sh -c "nohup ./demo_dev -n spike_qnxuser -m 600 -o 1000 > d1.log 2>&1 &"
    sudo -n sh -c "nohup ./demo_dev -n spike_user1 -m 600 -o 1001 > d2.log 2>&1 &"
    sleep 0.5; cat d0.log d1.log d2.log; ls -l /dev/spike_root /dev/spike_qnxuser /dev/spike_user1; ls -ld /data/home/root; id user1'
tb 'uname -a'

echo "== 1. exporter maps peer A to uid 1000 (qnxuser)"
start_exporter "-u 1000"
try /net/b/dev/spike_root | tee /tmp/m07_1
grep -q EACCES /tmp/m07_1; check $? "root-only device (0600 root) is refused: EACCES"
try /net/b/dev/spike_qnxuser | tee /tmp/m07_2
grep -q " ok " /tmp/m07_2; check $? "device owned by the mapped user is allowed"
try /net/b/dev/spike_user1 | tee /tmp/m07_3
grep -q EACCES /tmp/m07_3; check $? "device owned by another user is refused"
ta 'ls /net/b/data/home/root 2>&1 | head -2'
ta 'ls /net/b/data/home/root >/dev/null 2>&1'; [ $? != 0 ]; check $? "root's home directory (0710 root) cannot be listed"
tb 'sudo -n pidin -F "%a %N %U" | grep exporter' | tee /tmp/m07_p   # unprivileged pidin hides root processes
awk '$3=="0"' /tmp/m07_p | grep -q exporter && awk '$3=="1000"' /tmp/m07_p | grep -q exporter
check $? "listener runs as root (accept + fork only); the worker serving A runs as uid 1000"
tb 'tail -2 spike/exporter.log'

echo "== 2. the same exporter mapping peer A to uid 1001 (user1)"
start_exporter "-u 1001"
try /net/b/dev/spike_user1 | tee /tmp/m07_4; grep -q " ok " /tmp/m07_4; check $? "user1's device now allowed"
try /net/b/dev/spike_qnxuser | tee /tmp/m07_5; grep -q EACCES /tmp/m07_5; check $? "qnxuser's device now refused"
try /net/b/dev/spike_root | tee /tmp/m07_6; grep -q EACCES /tmp/m07_6; check $? "root-only device still refused"

echo "== 3. control: without the drop the worker runs as root and root-only access succeeds"
echo "   (this is the Qnet-style failure Tether forbids: root must never be forwarded)"
start_exporter ""
try /net/b/dev/spike_root | tee /tmp/m07_7; grep -q " ok " /tmp/m07_7; check $? "control: an un-dropped worker can open the root-only device"
ta 'ls /net/b/data/home/root | head -3'

echo "== restore: exporter with -u 1000"
start_exporter "-u 1000" > /dev/null
echo "== result: $fails failure(s)"
exit $fails
