#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make verify-qnx must take EVIDENCE_ROOT and TESTS from the command line and must refuse to run
# without node IPs, naming the fix. Checked without touching the nodes: the script is run from a copy
# of the repository's scripts in a temporary folder that has no logs/ip_* files.
set -u
cd "$(dirname "$0")/../.." || exit 1
fails=0
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/scripts"; cp scripts/verify_qnx.sh "$tmp/scripts/"
out=$(cd "$tmp" && EVIDENCE_ROOT=logs/review/x scripts/verify_qnx.sh 2>&1); rc=$?
[ "$rc" != 0 ] || { echo "FAIL: verify_qnx ran without node IPs"; fails=$((fails + 1)); }
echo "$out" | grep -q 'fix: run scripts/nodes_up.sh' || { echo "FAIL: no fix hint: $out"; fails=$((fails + 1)); }
[ ! -e "$tmp/logs/review/x" ] || { echo "FAIL: evidence folder created before the checks"; fails=$((fails + 1)); }
make -n verify-qnx EVIDENCE_ROOT=logs/review/x TESTS=M1.3 | grep -q 'EVIDENCE_ROOT="logs/review/x" TESTS="M1.3"' \
    || { echo "FAIL: make does not pass EVIDENCE_ROOT/TESTS"; fails=$((fails + 1)); }
exit "$fails"
