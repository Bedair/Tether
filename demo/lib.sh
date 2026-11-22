#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Shared by the demo scene scripts demo/NN-<name>.sh (sourced, not run).
# show NODE COMMAND prints the command as typed on that node ("node-a$ ...", "node-b$ ...") and runs it
# there over SSH; its real output follows. On the nodes every command starts in ~/tether/demo (the helper
# scripts of demo/node/, copied there by demo/00-setup.sh) with /data/tether/bin on PATH; nothing else
# is hidden. A non-zero exit status is printed, so a refusal is visible. DEMO_PAUSE=<seconds> (default 1)
# waits after each command so a recording is readable; tests use 0.
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
PAUSE=${DEMO_PAUSE:-1}
ENV_PREFIX='cd ~/tether/demo && PATH=/data/tether/bin:$PATH && export PATH && '
first=1
show() {
    local node=$1 cmd=$2 rc
    [ "$first" = 1 ] || echo
    first=0
    printf 'node-%s$ %s\n' "$node" "$cmd"
    case "$node" in
        a) ta "$ENV_PREFIX$cmd" 2>&1; rc=$? ;;
        b) tb "$ENV_PREFIX$cmd" 2>&1; rc=$? ;;
        *) echo "demo: unknown node $node"; return 2 ;;
    esac
    [ "$rc" = 0 ] || echo "(exit status $rc)"
    sleep "$PAUSE"
    return 0
}
