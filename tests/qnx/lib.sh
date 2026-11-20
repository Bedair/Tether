#!/bin/bash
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
