#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Demo scenes for the video (docs/DEMO_SCRIPT.md), run for real on the two QEMU nodes.
#   scripts/demo.sh setup        deploy-free start: node_setup + tether_up (after make build, scripts/deploy.sh)
#   scripts/demo.sh <1-7>        run one scene: each command is printed as "node-a$ ..." / "node-b$ ..." /
#                                "host$ ..." and then run on that node over SSH; its real output follows
#   scripts/demo.sh all          scenes 1-7 in order
# DEMO_PAUSE=<seconds> (default 1) waits after each command so a recording is readable; tests use 0.
# The commands here are the ones docs/DEMO_SCRIPT.md lists; tests/qnx/M8.3.sh runs every scene on QNX.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
PAUSE=${DEMO_PAUSE:-1}
BIN=/data/tether/bin
EV=/data/home/qnxuser/tether/tests/evil-peer

# show NODE COMMAND: print the command as typed on NODE, run it there, keep going on failure (refusals
# are part of the demo). The exit status is printed when it is not 0, so a refusal is visible.
show() {
    local node=$1 cmd=$2 rc
    printf '\nnode-%s$ %s\n' "$node" "$cmd"
    case "$node" in
        a) ta "$cmd" 2>&1; rc=$? ;;
        b) tb "$cmd" 2>&1; rc=$? ;;
        host) bash -c "$cmd" 2>&1; rc=$? ;;
        *) echo "demo: unknown node $node"; return 2 ;;
    esac
    [ "$rc" = 0 ] || echo "(exit status $rc)"
    sleep "$PAUSE"
    return 0
}
title() { printf '\n=== %s ===\n' "$1"; }

scene1() {
    title "Two QNX 8.0 nodes"
    show a "uname -a"
    show b "uname -a"
}
scene2() {
    title "Node B exports only what its policy lists"
    show b "sudo -n sed -n '/path: \/dev\/demo_sensor/,/priority/p' /data/tether/etc/policy.yaml"
    show a "$BIN/tether status"
}
scene3() {
    title "Unchanged programs on A use B's devices"
    show a "ls /net/qnxqemu-b/dev"
    show a "$BIN/demo-client /net/qnxqemu-b/dev/demo_sensor read"
    show a "cat /net/qnxqemu-b/data/share/hello.txt"
}
scene4() {
    title "B decides every permission; denials are logged"
    show a "$BIN/demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5"
    show a "cat /net/qnxqemu-b/etc/passwd"
    show a "rm -rf /tmp/rogue; $BIN/tether keygen qnxqemu-a /tmp/rogue > /dev/null; sudo -n $EV $TB_IP 7755 /tmp/rogue/node.crt /tmp/rogue/node.key $(tb "sudo -n $BIN/tether fingerprint /data/tether/etc/node.crt") hello"
    show b "sudo -n $BIN/tether audit -c /data/tether/etc/policy.yaml --denied --tail 3"
}
scene5() {
    title "Cut the link: explicit, bounded failure, fast recovery"
    show a "sudo -n timeout 60 python3 tether/tests/cut.py 1 /net/qnxqemu-b $TB_IP 7755 3 /net/qnxqemu-b/data/share/hello.txt"
    show a "grep -E '^(state|connects|link_losses|last_outage_ms|rtt_us):' /net/qnxqemu-b/.status"
}
scene6() {
    title "Measured on QEMU (not representative); raw data in evidence/"
    show host "grep -E 'op=(open|read64|devctl) ' evidence/M5.4/bench/summary.txt; grep 'bs=65536' evidence/M5.4/bench/summary.txt; grep '^link cut' evidence/M5.4/bench/summary.txt"
    show host "grep after-load evidence/M5.3/summary.txt"
    show host "for f in proto policy; do printf 'fuzz %s: ' \$f; grep 'Done [0-9]* runs' evidence/M2.2/fuzz_\$f.log | tail -1; done"
}
scene7() {
    title "Pure user space: restart B's tetherd, A recovers by itself"
    show b "sudo -n slay -f tetherd; sleep 1; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'; sleep 2"
    show a "$BIN/tether status"
    show a "cat /net/qnxqemu-b/data/share/hello.txt"
    show host "head -3 docs/CODELAB.md"
}

case "${1:-}" in
    setup) scripts/node_setup.sh | tail -1 && scripts/tether_up.sh start ;;
    [1-7]) "scene$1" ;;
    all) for s in 1 2 3 4 5 6 7; do "scene$s"; done ;;
    *) echo "usage: scripts/demo.sh setup|1-7|all"; exit 2 ;;
esac
