#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Prepare both QEMU nodes for Tether (idempotent; run after scripts/deploy.sh):
#   - local users: tether (uid 900, runs tetherd), tether_a (901, node A's requests on B),
#     tether_b (902, node B's requests on A); no login shell
#   - /data/tether/etc with this node's key and certificate (tether keygen on the node: the private key
#     never leaves it), owned by tether, mode 0700/0600
#   - /data/tether/etc/policy.yaml generated from tests/qnx/policies/<node>.yaml.in with the real
#     fingerprints and B's address; checked with tether check-policy on the node
#   - test data on B: /data/share (files, a FIFO) and /data/tether/secret.txt (root only, 0600)
# Prints the fingerprints. Usage: scripts/node_setup.sh
set -eu
cd "$(dirname "$0")/.."
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"
IP_A=$(cat logs/ip_a); IP_B=$(cat logs/ip_b)
# shellcheck disable=SC2086
on_node() { local ip=$1; shift; ssh $SSH_OPTS "qnxuser@$ip" "$@"; }

for ip in "$IP_A" "$IP_B"; do
    on_node "$ip" 'set -e
        add_user() { grep -q "^$1:" /etc/passwd || echo "$1:x:$2:$2:Tether $1:/data/tether:/bin/false" | sudo -n tee -a /etc/passwd >/dev/null
                     grep -q "^$1:" /etc/group || echo "$1::$2:" | sudo -n tee -a /etc/group >/dev/null; }
        add_user tether 900; add_user tether_a 901; add_user tether_b 902
        sudo -n mkdir -p /data/tether/etc
        sudo -n chown 900:900 /data/tether /data/tether/etc; sudo -n chmod 0755 /data/tether; sudo -n chmod 0700 /data/tether/etc
        sudo -n touch /data/tether/audit.log; sudo -n chown 900:900 /data/tether/audit.log; sudo -n chmod 0640 /data/tether/audit.log'
done
name_of() { [ "$1" = "$IP_A" ] && echo qnxqemu-a || echo qnxqemu-b; }
for ip in "$IP_A" "$IP_B"; do
    on_node "$ip" "sudo -n test -f /data/tether/etc/node.key || sudo -n /data/home/qnxuser/tether/bin/tether keygen $(name_of "$ip") /data/tether/etc >/dev/null
        sudo -n chown 900:900 /data/tether/etc/node.key /data/tether/etc/node.crt; sudo -n chmod 0600 /data/tether/etc/node.key"
done
FP_A=$(on_node "$IP_A" 'sudo -n /data/home/qnxuser/tether/bin/tether fingerprint /data/tether/etc/node.crt')
FP_B=$(on_node "$IP_B" 'sudo -n /data/home/qnxuser/tether/bin/tether fingerprint /data/tether/etc/node.crt')
echo "node A qnxqemu-a $IP_A $FP_A"
echo "node B qnxqemu-b $IP_B $FP_B"
mkdir -p logs
sed -e "s|@FP_A@|$FP_A|" tests/qnx/policies/b.yaml.in >logs/policy-b.yaml
sed -e "s|@FP_B@|$FP_B|" -e "s|@IP_B@|$IP_B|" tests/qnx/policies/a.yaml.in >logs/policy-a.yaml
# shellcheck disable=SC2086
scp -q $SSH_OPTS logs/policy-a.yaml "qnxuser@$IP_A:/tmp/policy.yaml"
# shellcheck disable=SC2086
scp -q $SSH_OPTS logs/policy-b.yaml "qnxuser@$IP_B:/tmp/policy.yaml"
for ip in "$IP_A" "$IP_B"; do
    on_node "$ip" 'sudo -n cp /tmp/policy.yaml /data/tether/etc/policy.yaml && sudo -n chown 900:900 /data/tether/etc/policy.yaml &&
        sudo -n chmod 0644 /data/tether/etc/policy.yaml && rm -f /tmp/policy.yaml &&
        sudo -n tether/bin/tether check-policy /data/tether/etc/policy.yaml | head -1'
done
on_node "$IP_B" 'set -e
    sudo -n mkdir -p /data/share/sub; sudo -n chmod 0777 /data/share
    echo "hello from node B" | sudo -n tee /data/share/hello.txt >/dev/null
    sudo -n sh -c "dd if=/dev/urandom of=/data/share/big.bin bs=65536 count=64 2>/dev/null"
    echo "nested" | sudo -n tee /data/share/sub/nested.txt >/dev/null
    sudo -n chmod 0644 /data/share/hello.txt /data/share/big.bin /data/share/sub/nested.txt
    # A writer or reader still blocked in open() of the old FIFO (a test that failed before its other end
    # appeared) would stay blocked forever once the FIFO is unlinked, and B'\''s pipe manager then answered
    # later blocked opens with EBUSY (BLOCKERS.md, 2026-11-21). An O_RDWR open never blocks on QNX and
    # releases them first.
    [ -p /data/share/fifo ] && sudo -n sh -c "exec 4<> /data/share/fifo; sleep 0.2"
    sudo -n rm -f /data/share/fifo; sudo -n mkfifo /data/share/fifo; sudo -n chmod 0666 /data/share/fifo
    pp=$(sudo -n pidin -p pipe 2>/dev/null | awk "NR==2 {print \$1}")
    if [ -n "$pp" ]; then
        left=$(sudo -n pidin -F "%a %N %J %B" | awk -v p="$pp" "\$3 == \"REPLY\" && \$4 == p && \$2 != \"pidin\" && \$2 != \"awk\" && \$2 != \"bash\"")
        [ -z "$left" ] || echo "node_setup: WARNING: processes blocked on B'\''s pipe manager (old FIFO opens?): $left. fix: sudo slay those pids on B"
    fi
    echo "root only" | sudo -n tee /data/tether/secret.txt >/dev/null; sudo -n chmod 0600 /data/tether/secret.txt
    sudo -n chown 0:0 /data/tether/secret.txt'
echo "node_setup: OK"
