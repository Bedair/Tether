#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Off-screen setup for the demo (run once before recording; after make build and scripts/deploy.sh):
# users, keys and data (scripts/node_setup.sh), B's demo policy (demo/policy-b.yaml.in: no test devices),
# the helper scripts of demo/node/ in ~/tether/demo on both nodes, then Tether started on both nodes
# (B's exporter with the demo policy) and A's link to B up.
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=tests/qnx/lib.sh
source tests/qnx/lib.sh
scripts/node_setup.sh | tail -1 || exit 1
fp_a=$(ta 'sudo -n /data/tether/bin/tether fingerprint /data/tether/etc/node.crt') || exit 1
mkdir -p logs
sed "s|@FP_A@|$fp_a|" demo/policy-b.yaml.in > logs/demo-policy-b.yaml
# shellcheck disable=SC2086
scp -q $SSH_OPTS logs/demo-policy-b.yaml "qnxuser@$TB_IP:/tmp/demo-policy.yaml" || exit 1
tb 'sudo -n cp /tmp/demo-policy.yaml /data/tether/etc/demo-policy.yaml && rm -f /tmp/demo-policy.yaml &&
    sudo -n chown 900:900 /data/tether/etc/demo-policy.yaml && sudo -n chmod 0644 /data/tether/etc/demo-policy.yaml &&
    sudo -n /data/tether/bin/tether check-policy /data/tether/etc/demo-policy.yaml | head -1' || exit 1
for n in a b; do
    "t$n" 'rm -rf ~/tether/demo && mkdir -p ~/tether/demo' || exit 1
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS demo/node/* "qnxuser@$([ $n = a ] && echo "$TA_IP" || echo "$TB_IP"):tether/demo/" || exit 1
    "t$n" 'chmod 0755 ~/tether/demo/*' || exit 1
done
tether_start > /dev/null
tb 'tether/demo/restart-tetherd > /dev/null' || exit 1   # ssh starts in the home directory
if wait_link_up 10; then echo "demo setup: OK (B exports demo/policy-b.yaml.in, A's link to B is up)"; exit 0; fi
echo "demo setup: A's link to B did not come up. fix: look at /tmp/tetherd.log on both nodes, run make doctor"
exit 1
