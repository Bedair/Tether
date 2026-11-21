#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# tether check-policy: exit 0 and a summary for the example policies, exit 1 with "file:line: ... fix:" for
# every invalid fixture, exit 2 for bad usage.
set -u
cd "$(dirname "$0")/../.." || exit 1
make -s -f mk/host.mk build/host/tether || exit 1
fails=0
for f in config/*.yaml; do
    out=$(build/host/tether check-policy "$f" 2>&1); rc=$?
    if [ "$rc" != 0 ] || ! echo "$out" | grep -q '^policy OK'; then echo "FAIL: $f: rc=$rc $out"; fails=$((fails + 1)); fi
done
n=0
for f in tests/policy/invalid/*.yaml; do
    n=$((n + 1))
    out=$(build/host/tether check-policy "$f" 2>&1); rc=$?
    if [ "$rc" != 1 ] || ! echo "$out" | grep -qE "^tether: policy INVALID: $f:[0-9]+: .*fix: "; then
        echo "FAIL: $f: rc=$rc $out"; fails=$((fails + 1))
    fi
done
build/host/tether check-policy >/dev/null 2>&1; [ $? = 2 ] || { echo "FAIL: usage exit code"; fails=$((fails + 1)); }
build/host/tether bogus >/dev/null 2>&1; [ $? = 2 ] || { echo "FAIL: unknown command exit code"; fails=$((fails + 1)); }
echo "check-policy: $(find config -name '*.yaml' | wc -l) valid, $n invalid fixtures, $fails failure(s)"
exit "$fails"
