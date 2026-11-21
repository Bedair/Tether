#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M4.4 proof for threat-model row 5 (Qnet's broadcast discovery): Tether finds peers only from the
# policy. Checks on QNX: every tetherd socket on both nodes is TCP (no UDP socket at all), connected
# only to the configured peer; a packet capture on B (tcpdump on vtnet0, the image's own tool) during
# start, link-up and traffic shows Tether packets only as unicast TCP between A and B on port 7755.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_stop
tb "sudo -n rm -f /tmp/cap.pcap; sudo -n sh -c 'nohup timeout 12 tcpdump -n -i vtnet0 -w /tmp/cap.pcap not port 22 > /tmp/tcpdump.log 2>&1 &'"
sleep 1.5
echo "== 1. start both nodes and use the link while B captures"
tether_start
ta "cat $NET/data/share/hello.txt; ls $NET/dev; dd if=$NET/data/share/big.bin of=/dev/null bs=65536 2>&1 | tail -1"
sleep 1

echo "== 2. sockets of tetherd (sockstat)"
# sockstat -4 without -P fails on this image ("cap_getprotobyname: divert"), so ask per protocol.
ta 'sudo -n sockstat -4 -P udp' | tee "$SCRATCH/ua"
tb 'sudo -n sockstat -4 -P udp' | tee "$SCRATCH/ub"
grep -q mdnsd "$SCRATCH/ua" && grep -q mdnsd "$SCRATCH/ub" && ! grep -q tetherd "$SCRATCH/ua" "$SCRATCH/ub"
check $? "the UDP socket lists of both nodes (mdnsd, dhcpcd) contain no tetherd socket"
ta 'sudo -n sockstat -4 -P tcp | head -1; sudo -n sockstat -4 -P tcp | grep tetherd' | tee "$SCRATCH/sa"
tb 'sudo -n sockstat -4 -P tcp | head -1; sudo -n sockstat -4 -P tcp | grep tetherd' | tee "$SCRATCH/sb"
grep 'tetherd' "$SCRATCH/sa" | grep -q " $TA_IP:[0-9]* *$TB_IP:7755" && [ "$(grep -c tetherd "$SCRATCH/sa")" = 1 ]
check $? "A's tetherd has exactly one socket: TCP to B's configured address $TB_IP:7755"
grep -q 'tetherd.* \*:7755 ' "$SCRATCH/sb" && grep 'tetherd' "$SCRATCH/sb" | grep -v '\*:7755' | grep -q " $TB_IP:7755 *$TA_IP:"
check $? "B's tetherd listens on TCP 7755 and its only connection is from A"
sleep 9   # let the capture end (timeout 12 s)

echo "== 3. packet capture on B (tcpdump on vtnet0, 12 s, SSH excluded)"
tb 'cat /tmp/tcpdump.log'
count() { tb "sudo -n tcpdump -n -r /tmp/cap.pcap '$1' 2>/dev/null | wc -l" | tr -d ' '; }
all=$(count 'ip or ip6 or arp'); t=$(count 'tcp port 7755')
bm=$(count 'port 7755 and (ether broadcast or ether multicast or ip broadcast or ip multicast)')
other=$(count "port 7755 and not (host $TA_IP and host $TB_IP)")
udp=$(count 'udp port 7755')
echo "packets: all=$all tether(tcp 7755)=$t tether-broadcast/multicast=$bm tether-not-between-A-and-B=$other udp-7755=$udp"
[ "$t" -gt 50 ]; check $? "the capture saw the Tether traffic ($t packets on TCP 7755)"
[ "$bm" = 0 ] && [ "$udp" = 0 ]; check $? "none of them is broadcast or multicast, none is UDP"
[ "$other" = 0 ]; check $? "every Tether packet is between A and B"
echo "Broadcast and multicast packets in the same window (from other system services, by port):"
tb "sudo -n tcpdump -n -r /tmp/cap.pcap 'ether broadcast or ether multicast' 2>/dev/null | sed -E 's/^[0-9:.]+ //' | awk '{print \$1, \$2, \$3, \$4}' | sort | uniq -c | sort -rn | head -10"
tb 'sudo -n rm -f /tmp/cap.pcap /tmp/tcpdump.log'
tether_stop
finish
