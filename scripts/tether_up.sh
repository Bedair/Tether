#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Start or stop Tether on the two QEMU nodes (after scripts/deploy.sh and scripts/node_setup.sh).
#   scripts/tether_up.sh start   B: demo devices + exporter (uid tether, only setuid:901-902 and
#                                setgid:900-902 added); A: proxy (uid tether, only pathspace added);
#                                waits until A's link to B is up and prints both log tails
#   scripts/tether_up.sh stop    stop tetherd and the demo devices on both nodes
# The commands it runs on the nodes are in tests/qnx/lib.sh (tether_start, tether_stop).
set -u
cd "$(dirname "$0")/.." || exit 1
# shellcheck source=tests/qnx/lib.sh
source tests/qnx/lib.sh
case "${1:-}" in
    start)
        tether_start
        if wait_link_up 10; then echo "tether_up: link A -> B is up: try  ssh qnxuser@$TA_IP cat $NET/data/share/hello.txt"; exit 0; fi
        echo "tether_up: the link did not come up. fix: look at /tmp/tetherd.log on both nodes, run make doctor"; exit 1 ;;
    stop) tether_stop; echo "tether_up: stopped"; exit 0 ;;
    *) echo "usage: scripts/tether_up.sh start|stop"; exit 2 ;;
esac
