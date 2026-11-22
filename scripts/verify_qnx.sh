#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make verify-qnx: build with qcc, deploy to both QEMU nodes over SSH, run the two-node tests, save evidence.
#   EVIDENCE_ROOT=evidence (default)   where evidence folders go; the reviewer uses logs/review/<iter>
#   TESTS="M1.3 M3.1"                  run only these tests (default: every tests/qnx/*.sh)
# Each test tests/qnx/<task-id>.sh runs on the host, drives the nodes with the ta/tb helpers, prints
# PASS/FAIL lines and exits with the number of failures. Its evidence goes to $EVIDENCE_ROOT/<task-id>/:
# commands.txt, output.txt, uname-target-a.txt, uname-target-b.txt, date.txt (the folder is recreated).
# Non-interactive: ssh runs with BatchMode, nothing prompts.
set -u
cd "$(dirname "$0")/.." || exit 1
here=$(pwd)
EVIDENCE_ROOT=${EVIDENCE_ROOT:-evidence}
TESTS=${TESTS:-}
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"

for n in a b; do
    if [ ! -s "logs/ip_$n" ]; then
        echo "verify-qnx: no IP for node $n in logs/ip_$n. fix: run scripts/nodes_up.sh"; exit 1
    fi
done
TA_IP=$(cat logs/ip_a); TB_IP=$(cat logs/ip_b)
export TA_IP TB_IP
for ip in "$TA_IP" "$TB_IP"; do
    # shellcheck disable=SC2086
    if ! timeout 15 ssh $SSH_OPTS "qnxuser@$ip" true 2>/dev/null; then
        echo "verify-qnx: node $ip does not answer over SSH. fix: run scripts/nodes_up.sh"; exit 1
    fi
    # The VMs run no NTP and drift by seconds per hour: sync before every run (certificate validity).
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$ip" "sudo -n toybox date -u -s @$(date +%s) >/dev/null" || {
        echo "verify-qnx: cannot set the clock on $ip (needs sudo -n on the target)"; exit 1; }
done
# A node whose boot-time clock calibration is off makes every timing check wrong (AUDIT.1).
python3 -I scripts/check_clock_rate.py "$TA_IP" "$TB_IP" || {
    echo "verify-qnx: a node's clock does not run at the host's speed. fix: run scripts/nodes_up.sh (it reboots such a node)"; exit 1; }

echo "verify-qnx: building"
make -s build || { echo "verify-qnx: make build failed"; exit 1; }
scripts/deploy.sh "$TA_IP" "$TB_IP" || { echo "verify-qnx: deploy failed"; exit 1; }

if [ -z "$TESTS" ]; then
    TESTS=$(find tests/qnx -maxdepth 1 -name 'M*.sh' -printf '%f\n' | sed 's/\.sh$//' | sort -V)
fi
total=0; failed=()
summary="$EVIDENCE_ROOT/verify-qnx-summary.txt"
mkdir -p "$EVIDENCE_ROOT"
: >"$summary"
for t in $TESTS; do
    script="tests/qnx/$t.sh"
    if [ ! -f "$script" ]; then echo "verify-qnx: no test $script"; failed+=("$t"); continue; fi
    dir="$EVIDENCE_ROOT/$t"
    rm -rf "$dir"; mkdir -p "$dir"
    date -Is >"$dir/date.txt"
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$TA_IP" 'uname -a' >"$dir/uname-target-a.txt"
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$TB_IP" 'uname -a' >"$dir/uname-target-b.txt"
    echo "verify-qnx: running $t (evidence: $dir)"
    SCRATCH="$here/$dir" timeout 900 scripts/evrun.sh "$dir" "$script" >/dev/null
    rc=$(sed -n 's/^\[exit \([0-9]*\)\]$/\1/p' "$dir/output.txt" | tail -1)
    passes=$(grep -c '^PASS:' "$dir/output.txt")
    fails=$(grep -c '^FAIL:' "$dir/output.txt")
    line="$t: $passes passed, $fails failed, exit ${rc:-none}"
    echo "verify-qnx: $line"
    echo "$line" >>"$summary"
    total=$((total + 1))
    if [ "${rc:-1}" != 0 ] || [ "$fails" != 0 ] || [ "$passes" = 0 ]; then failed+=("$t"); fi
done
if [ ${#failed[@]} -eq 0 ]; then
    echo "verify-qnx: OK ($total test(s)); summary in $summary"
    exit 0
fi
echo "verify-qnx: FAILED: ${failed[*]} (see $EVIDENCE_ROOT/<test>/output.txt)"
exit 1
