#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M3.2 exporter: export allowlist, operation allowlist, devctl allowlist, per-peer worker as the mapped
# user (B's own permission checks apply), non-root listener with only setuid/setgid for the mapped
# uids, limits (open handles, requests in flight). Every denial is audited.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -2
tb 'echo "only root may read this" | sudo -n tee /data/share/rootonly.txt >/dev/null; sudo -n chmod 0600 /data/share/rootonly.txt; sudo -n chown 0:0 /data/share/rootonly.txt'
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
tether_start
DC="/data/tether/bin/demo-client"
denied() { tb "sudo -n grep -c 'result=DENIED:.*$1' /data/tether/audit.log" | grep -qv '^0$'; }

echo "== 1. non-root listener; per-peer worker runs as the mapped user"
ta "cat $NET/data/share/hello.txt" >/dev/null
tb 'sudo -n pidin -p tetherd -F "%a %N %U"' | tee "$SCRATCH/p"
grep -qE 'tetherd +900 *$' "$SCRATCH/p"; check $? "exporter listener runs as uid 900 (tether), started with only setuid:901-902 and setgid:900-902"
tb 'grep -h "serving as" /tmp/tetherd.log | tail -1' | tee "$SCRATCH/s"
grep -qE 'tetherd +901 *$' "$SCRATCH/p" && grep -q 'serving as user tether_a (uid 901 gid 901)' "$SCRATCH/s"
check $? "the worker serving qnxqemu-a runs as uid/gid 901 (tether_a)"
! grep -qE 'tetherd +0 *$' "$SCRATCH/p"; check $? "no tetherd process on B runs as root"

echo "== 2. export allowlist (deny by default)"
r=$(ta "cat $NET/etc/passwd 2>&1"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "a path that is not exported is refused (EACCES)"
denied 'not exported'; check $? "...and the denial is in B's audit log"
r=$(ta "ls $NET/data/tether 2>&1"); echo "$r"
[ "$(ta "ls $NET/data" | tr '\n' ' ')" = "share tether " ]; check $? "synthetic /data lists only share and tether"

echo "== 3. operation allowlist"
r=$(ta "echo x > $NET/dev/zero" 2>&1); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "write to /dev/zero (ops: open, read, stat) is refused"
denied 'write access not allowed'; check $? "...audited"
r=$(ta "cat $NET/data/tether/secret.txt 2>&1"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "read of a stat-only export is refused"
r=$(ta "ls -l $NET/data/tether/secret.txt"); echo "$r"
echo "$r" | grep -q '^-rw-------  1 root'; check $? "...but stat is allowed and shows B's owner and mode"

echo "== 4. devctl allowlist on the demo sensor"
ta "$DC $NET/dev/demo_sensor read; $DC $NET/dev/demo_sensor rate 50; $DC $NET/dev/demo_sensor stats" | tee "$SCRATCH/d"
grep -q 'demo_sensor seq=' "$SCRATCH/d" && grep -q 'rate set to 50' "$SCRATCH/d" && grep -q 'rate_hz=50' "$SCRATCH/d"
check $? "allowed devctls (SET_RATE, GET_STATS) work across nodes"
r=$(ta "$DC $NET/dev/demo_sensor calibrate 500"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "DCMD_DEMO_CALIBRATE (not in devctl_allow) is refused"
denied 'devctl 0x80040564 not in devctl_allow'; check $? "...audited with the command code"
r=$(tb "$DC /dev/demo_sensor stats"); echo "B local: $r"
echo "$r" | grep -q 'rate_hz=50'; check $? "the allowed SET_RATE really changed B's device"

echo "== 5. B's own permissions apply to the mapped user"
r=$(ta "cat $NET/data/share/rootonly.txt 2>&1"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "a root-only 0600 file inside an export is refused by B's file system"
tb "sudo -n grep 'rootonly' /data/tether/audit.log | tail -1"
tb "sudo -n grep 'rootonly' /data/tether/audit.log | tail -1" | grep -q 'result=Permission denied'; check $? "...audited as the OS result, not a policy denial"

echo "== 6. limits"
ta "python3 tether/tests/tt.py hold-open 70 $NET/data/share/hello.txt" | tee "$SCRATCH/h"
grep -q 'opened=64 errors=EMFILE:6' "$SCRATCH/h"; check $? "max_open_per_peer 64: the 65th open gets EMFILE"
# A slow device (B's spike_slow holds every read 5 s), not a FIFO: B's pipe manager answers some blocked
# FIFO opens with EBUSY (a platform observation, tests/qnx/fifo_ebusy.sh), which freed slots early.
ta "python3 tether/tests/tt.py par-read 40 $NET/dev/spike_slow" | tee "$SCRATCH/i"
grep -q '^EAGAIN count=8 ' "$SCRATCH/i" && grep -q '^ETIMEDOUT count=32 ' "$SCRATCH/i"
check $? "max_inflight_per_peer 32: 40 held reads on a slow device -> 32 time out at the deadline, 8 get EAGAIN"
awk '/^EAGAIN/ { sub("max_ms=", "", $4); exit !($4 + 0 < 500) }' "$SCRATCH/i"
check $? "...and the 8 refused reads get EAGAIN at once (under 500 ms), not at the deadline"
# B's spike_slow serves one read at a time and cannot take unblock requests while it sleeps, so closing
# these handles waits seconds in it: B closes on its own thread, the link must stay up meanwhile.
sleep 1.5
n=$(ta 'grep -c "link down" /tmp/tetherd.log'); echo "link-down lines on A: $n"
[ "$n" = 0 ]; check $? "the link stays up while B's slow device holds reads and closes (heartbeats keep flowing)"
denied 'too many requests in flight'; check $? "...audited"
sleep 0.5
r=$(ta "python3 tether/tests/tt.py time-open $NET/data/share/hello.txt"); echo "$r"
echo "$r" | grep -q '^ok'; check $? "the peer is served normally afterwards"
[ "$(status_field in_flight)" = 0 ] && [ "$(status_field open_handles)" = 0 ]; check $? "no leaks on A"
tb 'sudo -n tail -4 /data/tether/audit.log'
tether_stop
finish
