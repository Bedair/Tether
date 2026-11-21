#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Shared helpers for tests/qnx/*.sh (sourced). Needs TA_IP and TB_IP (scripts/verify_qnx.sh exports them).
# shellcheck disable=SC2034
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"
: "${TA_IP:=$(cat "$(dirname "${BASH_SOURCE[0]}")/../../logs/ip_a")}"
: "${TB_IP:=$(cat "$(dirname "${BASH_SOURCE[0]}")/../../logs/ip_b")}"
SCRATCH=${SCRATCH:-$(mktemp -d)}
fails=0
# shellcheck disable=SC2086
ta() { timeout 120 ssh $SSH_OPTS "qnxuser@$TA_IP" "$@"; }
# shellcheck disable=SC2086
tb() { timeout 120 ssh $SSH_OPTS "qnxuser@$TB_IP" "$@"; }
# check <exit-status> <description>: record a PASS or FAIL line
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }
finish() { echo "== result: $fails failure(s)"; exit "$fails"; }

# Tether on the two nodes. B: exporter as root (it switches to the mapped users) plus test devices;
# A: proxy as uid tether with only the path-space ability added.
TETHERD=/data/tether/bin/tetherd
POLICY=/data/tether/etc/policy.yaml
NET=/net/qnxqemu-b
# Non-root exporter (M3.2): uid tether, may only become the mapped users 901-902. setgid must include the
# listener's own gid 900, because QNX also checks the supplementary group being dropped.
EXPORTER_ABILITIES="-A nonroot,allow,setuid:901-902 -A nonroot,allow,setgid:900-902"
tether_stop() {
    ta 'sudo -n slay -f -Q tetherd >/dev/null 2>&1; true'
    tb 'sudo -n slay -f -Q tetherd >/dev/null 2>&1; for p in demo_dev demo-sensor; do sudo -n slay -f -Q $p >/dev/null 2>&1; done; true'
    sleep 0.5
}
tether_start() {  # $1: extra tetherd options on A (e.g. -v)
    tether_stop
    tb "cd spike && sudo -n sh -c 'nohup ./demo_dev > /tmp/demo.log 2>&1 &'
        sudo -n sh -c 'nohup ./demo_dev -n spike_slow -d 5000 > /tmp/slow.log 2>&1 &'
        [ -x /data/tether/bin/demo-sensor ] && sudo -n sh -c 'nohup /data/tether/bin/demo-sensor > /tmp/sensor.log 2>&1 &'
        sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'; sleep 0.7; tail -1 /tmp/tetherd.log"
    ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c $POLICY ${1:-} > /tmp/tetherd.log 2>&1 &'
        i=0; while [ \$i -lt 30 ] && ! grep -q 'link up' /tmp/tetherd.log; do sleep 0.1; i=\$((i+1)); done; tail -1 /tmp/tetherd.log"
}
# Wait until A's link is up again (after a cut or restart), at most $1 seconds.
wait_link_up() {
    ta "i=0; while [ \$i -lt $((${1:-5} * 10)) ]; do grep -q '^state: up' $NET/.status 2>/dev/null && exit 0; sleep 0.1; i=\$((i+1)); done; exit 1"
}
status_field() { ta "sed -n 's/^$1: //p' $NET/.status"; }
