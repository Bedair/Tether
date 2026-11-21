#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M8.3 demo script: every scene of docs/DEMO_SCRIPT.md, run with scripts/demo.sh on the two QEMU nodes,
# shows what its caption says. The transcript is the evidence (and what the video records).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
export DEMO_PAUSE=0
scripts/demo.sh setup | tail -2
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
run() { scripts/demo.sh "$1" 2>&1 | tee "$SCRATCH/s$1"; }
has() { grep -qE -- "$2" "$SCRATCH/s$1"; }

run 1
[ "$(grep -cE '^QNX qnxqemu(-b)? 8\.0\.0 ' "$SCRATCH/s1")" = 2 ]; check $? "scene 1: uname shows QNX 8.0.0 on both nodes"
run 2
has 2 'devctl_allow: \[DCMD_DEMO_GET_STATS' && has 2 'qnxqemu-b +up'; check $? "scene 2: B's export entry and A's status with B up"
run 3
has 3 'demo_sensor' && has 3 'demo_sensor seq=[0-9]+ temp_c=' && has 3 '^hello from node B$'; check $? "scene 3: ls, the demo client and cat work over /net"
run 4
has 4 '^calibrate: Permission denied'; check $? "scene 4: the CALIBRATE devctl is refused"
[ "$(grep -c 'Permission denied' "$SCRATCH/s4")" -ge 2 ]; check $? "scene 4: the unexported path is refused too"
has 4 "HELLO as 'evil-peer' -> connection closed by the server"; check $? "scene 4: a certificate that is not pinned is refused"
has 4 'op=connect .*DENIED' && has 4 'path=/etc/passwd result=DENIED'; check $? "scene 4: tether audit shows the denials"
run 5
has 5 '^run=1 .*during_cut=(EHOSTDOWN|ETIMEDOUT) .*result=ok' ; check $? "scene 5: the request during the cut fails explicitly, the first one after it succeeds"
has 5 '^state: up'; check $? "scene 5: .status says up again"
run 6
has 6 'op=read64' && has 6 'mib_per_s=20.8' && has 6 'after-load-p30' && has 6 '^fuzz proto: Done [0-9]+ runs in 1801 second' && has 6 '^fuzz policy: Done [0-9]+ runs in 1801 second'; check $? "scene 6: the committed numbers are shown"
run 7
has 7 'qnxqemu-b +up' && has 7 '^hello from node B$'; check $? "scene 7: after B's tetherd restart A is up again and serves"
has 7 'Codelab|codelab|forwarding resource manager'; check $? "scene 7: the codelab title is shown"
finish
