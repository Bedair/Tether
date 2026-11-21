#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# The disk check stops the run (exit 2) below MIN_GB, warns (exit 1) below WARN_GB, passes otherwise.
set -u
cd "$(dirname "$0")/../.." || exit 1
fails=0
expect() { # want_rc env...
    local want=$1; shift
    env "$@" scripts/check_disk.sh >/dev/null; local rc=$?
    if [ "$rc" != "$want" ]; then echo "FAIL: check_disk with $* exited $rc, want $want"; fails=$((fails + 1)); fi
}
expect 2 MIN_GB=1000000 WARN_GB=1000001
expect 1 MIN_GB=1 WARN_GB=1000000
expect 0 MIN_GB=1 WARN_GB=2
out=$(MIN_GB=1000000 WARN_GB=1000001 scripts/check_disk.sh)
echo "$out" | grep -q 'fix:' || { echo "FAIL: the stop message has no fix hint"; fails=$((fails + 1)); }
exit "$fails"
