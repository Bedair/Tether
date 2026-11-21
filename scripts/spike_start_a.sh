#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Start the M0 spike services on a target: demo devices and the loopback proxy at /net/local.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
source "$here/scripts/qnxenv.sh"
ip=${1:-$TA_IP}
ssh $SSH_OPTS "qnxuser@$ip" 'cd spike
sudo -n sh -c "nohup ./demo_dev > demo.log 2>&1 &"
sudo -n sh -c "nohup ./demo_dev -n spike_slow -d 3000 > slow.log 2>&1 &"
sudo -n sh -c "nohup ./proxy -L -u 1000 -v > proxy.log 2>&1 &"
sleep 1; cat demo.log slow.log proxy.log'
