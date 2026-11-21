#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the M0 spike with qcc and copy it to a target (default: target A).
# Usage: scripts/spike_deploy.sh [ip]   Stops running spike processes there first.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
source "$here/scripts/qnxenv.sh"
ip=${1:-$TA_IP}
make -s -C "$here/spike"
ssh $SSH_OPTS "qnxuser@$ip" 'mkdir -p spike
for p in proxy exporter demo_dev; do sudo -n slay -f -Q $p >/dev/null 2>&1; done
for i in 1 2 3 4 5 6 7 8 9 10; do pidin -F "%N" | grep -qE "^(proxy|exporter|demo_dev)$" || exit 0; sleep 0.3; done
for p in proxy exporter demo_dev; do sudo -n slay -f -Q -9 $p >/dev/null 2>&1; done; sleep 0.5; true'
# Copy to a staging folder, then rename over the old files (works even if one is still running).
ssh $SSH_OPTS "qnxuser@$ip" 'rm -rf spike/.new; mkdir -p spike/.new spike/tests'
scp -q $SSH_OPTS "$here"/build/spike/* "qnxuser@$ip:spike/.new/"
scp -q $SSH_OPTS "$here"/spike/tests/*.sh "qnxuser@$ip:spike/tests/"
ssh $SSH_OPTS "qnxuser@$ip" 'for f in spike/.new/*; do mv -f "$f" spike/; done; rmdir spike/.new'

echo "deployed spike to $ip"
