#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Source this: sets QNX SDK env, target A IP and an ssh helper.
# shellcheck disable=SC1090
# shellcheck source=/dev/null
source ~/qnx800/qnxsdp-env.sh >/dev/null
QEMU_A_DIR=${QEMU_A_DIR:-$HOME/qnx800/images/qemu/qemu}
TA_IP=${TA_IP:-$(cd "$QEMU_A_DIR" && mkqnximage --getip 2>/dev/null)}
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"
ta() { ssh $SSH_OPTS "qnxuser@$TA_IP" "$@"; }
ta_put() { scp -q $SSH_OPTS "$@" "qnxuser@$TA_IP:/data/home/qnxuser/"; }
export TA_IP SSH_OPTS
export -f ta ta_put
# Node B (scripts/qemu_b.sh): same key, same known_hosts (the image copy has the same host key).
TB_IP=${TB_IP:-$("$(dirname "${BASH_SOURCE[0]}")/qemu_b.sh" ip 2>/dev/null)}
tb() { ssh $SSH_OPTS "qnxuser@$TB_IP" "$@"; }
export TB_IP
export -f tb
