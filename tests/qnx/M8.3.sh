#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M8.3 / VIDEO.4 demo scenes: every terminal scene of docs/DEMO_SCRIPT.md (demo/NN-name.sh) runs on the two
# QEMU nodes and shows what its caption says; the demo export policy has no test devices; every command
# and output line fits the 88-column terminal of the video. The transcript is the evidence (and what the video records).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
export DEMO_PAUSE=0
demo/00-setup.sh | tail -1
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
run() { "demo/$1.sh" 2>&1 | tee "$SCRATCH/$1"; }
has() { grep -qE -- "$2" "$SCRATCH/$1"; }

run 01-nodes
[ "$(grep -cE '^QNX qnxqemu(-b)? 8\.0\.0 ' "$SCRATCH/01-nodes")" = 2 ]; check $? "01-nodes: uname shows QNX 8.0.0 on both nodes"
run 02-export
has 02-export 'devctl_allow: \[DCMD_DEMO_GET_STATS' && has 02-export 'qnxqemu-b +up'; check $? "02-export: B's export entry and A's status with B up"
! has 02-export 'spike_' && has 02-export '^  /dev/demo_sensor +char device'; check $? "02-export: tether ls shows the demo exports and no test device"
run 03-use
has 03-use '^demo_sensor$' && ! has 03-use 'spike_' && has 03-use 'demo_sensor seq=[0-9]+ temp_c=' && has 03-use '^hello from node B$'
check $? "03-use: ls (no test devices), the demo client and cat work over /net"
run 04-deny
has 04-deny '^calibrate: Permission denied'; check $? "04-deny: the CALIBRATE devctl is refused"
has 04-deny '^cat: /net/qnxqemu-b/etc/passwd: Permission denied'; check $? "04-deny: the unexported path is refused"
has 04-deny "^new key and certificate, name qnxqemu-a" && has 04-deny "HELLO as 'evil-peer' -> connection closed by the server"
check $? "04-deny: a certificate that is not pinned is refused"
has 04-deny 'qnxqemu-a  devctl  /dev/demo_sensor  DENIED' && has 04-deny 'qnxqemu-a  open  /etc/passwd  DENIED' &&
    has 04-deny 'connect  DENIED' && has 04-deny 'fingerprint is not pinned'; check $? "04-deny: B's audit log shows all three denials"
run 05-cut
has 05-cut '^detected: link down after [0-9.]+ ms: no heartbeat' && has 05-cut '^request:  read during the cut -> (EHOSTDOWN|ETIMEDOUT) after' &&
    has 05-cut '^restored: first read ok after [0-9.]+ ms'; check $? "05-cut: detection, an explicit error during the cut, recovery"
has 05-cut '^state: up'; check $? "05-cut: .status says up again"
run 06-restart
has 06-restart '^killed:   tetherd \(pids? [0-9 ]+\) with SIGKILL; left running: 0$' && has 06-restart '^started:  tetherd \(pid [0-9]+\) as uid 900$'
check $? "06-restart: B's tetherd killed with SIGKILL and started again as uid 900"
has 06-restart 'qnxqemu-b +up' && has 06-restart '^hello from node B$'; check $? "06-restart: A is up again and serves"
long=$(cat "$SCRATCH"/0[1-6]-* | awk 'length($0) > 88')
[ -z "$long" ]; check $? "every command and output line fits 88 columns (no wrap in the video)${long:+: $long}"
tether_start > /dev/null   # back to the test policy for the tests that follow
finish
