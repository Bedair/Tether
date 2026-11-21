#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M1.3: make build + deploy. The binaries on both nodes are the ones built on the host with qcc, they
# run on QNX 8.0, and an end-to-end request crosses the nodes (M0 spike proxy on A, exporter on B).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
echo "== nodes: A=$TA_IP B=$TB_IP"
for node in ta tb; do
    u=$($node 'uname -a'); echo "$u"
    case "$u" in QNX*" 8.0.0 "*) r=0 ;; *) r=1 ;; esac
    check $r "$node runs QNX 8.0.0"
done

echo "== deployed binaries equal the host build (sha256)"
for f in build/x86_64/spike/*; do
    b=$(basename "$f")
    want=$(sha256sum "$f" | cut -d' ' -f1)
    file "$f" | grep -q 'ELF 64-bit.*x86-64'; check $? "$b is an x86-64 ELF built by qcc"
    for node in ta tb; do
        got=$($node "openssl dgst -sha256 -r spike/$b" | cut -d' ' -f1)
        [ "$got" = "$want" ]; check $? "$node: spike/$b sha256 matches (${want:0:12})"
    done
done

echo "== the build runs on QNX: remote read across nodes with the M0 spike"
tb 'cd spike; echo "verify-qnx on $(hostname)" > ~/m13.txt
    sudo -n sh -c "nohup ./exporter -u 1000 > exporter.log 2>&1 &"; sleep 0.5; cat exporter.log'
ta "cd spike; sudo -n sh -c 'nohup ./proxy -m /net/b -R $TB_IP:7755 -d 2000 -u 1000 > proxy_b.log 2>&1 &'; sleep 0.5; cat proxy_b.log"
out=$(ta 'cat /net/b/data/home/qnxuser/m13.txt'); echo "$out"
[ "$out" = "verify-qnx on qnxqemu-b" ]; check $? "node A reads a file that exists only on node B"
n=$(ta 'head -c 4096 /net/b/dev/zero | wc -c' | tr -d ' ')
[ "$n" = 4096 ]; check $? "head -c 4096 /net/b/dev/zero returns 4096 bytes"
ta 'sudo -n slay -f -Q proxy'; tb 'sudo -n slay -f -Q exporter; rm -f ~/m13.txt'
sleep 0.5
ta 'test ! -e /net/b'; check $? "cleanup: /net/b detached after the proxy stops"
finish
