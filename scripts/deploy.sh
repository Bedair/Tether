#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Copy the QNX build to one or more nodes over SSH (default: both nodes from logs/ip_a and logs/ip_b).
#   build/<arch>/bin/*      -> ~/tether/bin/
#   tests/qnx/target/*      -> ~/tether/tests/
#   build/<arch>/spike/*    -> ~/spike/   (M0 spike, plus spike/tests/*.sh -> ~/spike/tests/)
#   ~/tether/bin/*          -> /data/tether/bin/ (root-owned copy the daemon users can run)
# Stops running Tether and spike processes on the node first. Files are staged and then renamed, so a
# binary that is still running does not block the copy.
# Usage: scripts/deploy.sh [ip...]
set -eu
cd "$(dirname "$0")/.."
ARCH=${ARCH:-x86_64}
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"
if [ $# -eq 0 ]; then set -- "$(cat logs/ip_a)" "$(cat logs/ip_b)"; fi
procs="tetherd demo-sensor demo-client proxy exporter demo_dev"
for ip in "$@"; do
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$ip" "for p in $procs; do sudo -n slay -f -Q \$p >/dev/null 2>&1; done
        for i in 1 2 3 4 5 6 7 8 9 10; do pidin -F '%N' | grep -qE '^($(echo "$procs" | tr ' ' '|'))\$' || break; sleep 0.3; done
        for p in $procs; do sudo -n slay -f -Q -9 \$p >/dev/null 2>&1; done
        rm -rf tether/.new spike/.new; mkdir -p tether/bin tether/tests tether/.new/bin tether/.new/tests spike/.new spike/tests; true"
    if [ -d "build/$ARCH/bin" ] && [ -n "$(ls -A "build/$ARCH/bin")" ]; then
        # shellcheck disable=SC2086
        scp -q $SSH_OPTS "build/$ARCH/bin/"* "qnxuser@$ip:tether/.new/bin/"
    fi
    if [ -d "build/$ARCH/tests" ] && [ -n "$(ls -A "build/$ARCH/tests")" ]; then
        # shellcheck disable=SC2086
        scp -q $SSH_OPTS "build/$ARCH/tests/"* "qnxuser@$ip:tether/.new/tests/"
    fi
    mapfile -t target_files < <(find tests/qnx/target -maxdepth 1 -type f)   # regular files only (no __pycache__)
    if [ ${#target_files[@]} -gt 0 ]; then
        # shellcheck disable=SC2086
        scp -q $SSH_OPTS "${target_files[@]}" "qnxuser@$ip:tether/.new/tests/"
    fi
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS "build/$ARCH/spike/"* "qnxuser@$ip:spike/.new/"
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS spike/tests/*.sh spike/tests/*.py "qnxuser@$ip:spike/tests/"
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$ip" 'for d in bin tests; do for f in tether/.new/$d/*; do [ -e "$f" ] && mv -f "$f" tether/$d/; done; done
        for f in spike/.new/*; do mv -f "$f" spike/; done; rm -rf tether/.new spike/.new
        # System copy for the daemon users (they cannot read the qnxuser home folder).
        sudo -n mkdir -p /data/tether/bin && for f in tether/bin/*; do [ -e "$f" ] || continue
            sudo -n rm -f "/data/tether/bin/${f##*/}"; sudo -n cp "$f" /data/tether/bin/; done
        sudo -n chmod 0755 /data/tether/bin /data/tether/bin/* 2>/dev/null; true'
    echo "deploy: $ip done"
done
