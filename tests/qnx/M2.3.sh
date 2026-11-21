#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M2.3 on QNX: the qcc-built `tether check-policy` accepts the example policies and rejects every invalid
# fixture with a line number and a fix, with exactly the same messages as the host build.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
make -s -f mk/host.mk build/host/tether || exit 1
ta 'rm -rf tether/policy-test; mkdir -p tether/policy-test/config tether/policy-test/tests/policy/invalid'
# shellcheck disable=SC2086
scp -q $SSH_OPTS config/*.yaml "qnxuser@$TA_IP:tether/policy-test/config/"
# shellcheck disable=SC2086
scp -q $SSH_OPTS tests/policy/invalid/*.yaml "qnxuser@$TA_IP:tether/policy-test/tests/policy/invalid/"
ta 'uname -a; file tether/bin/tether 2>/dev/null || ls -l tether/bin/tether'
for f in config/*.yaml tests/policy/invalid/*.yaml; do
    q=$(ta "cd tether/policy-test && ../bin/tether check-policy $f 2>&1; echo \"exit \$?\"")
    h=$(build/host/tether check-policy "$f" 2>&1; echo "exit $?")
    case "$f" in config/*) want="exit 0" ;; *) want="exit 1" ;; esac
    echo "$q" | tail -2
    [ "$q" = "$h" ] && [ "$(echo "$q" | tail -1)" = "$want" ]
    check $? "QNX check-policy $f: $want, output identical to the host build"
done
finish
