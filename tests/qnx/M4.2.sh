#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M4.2 negative tests: unknown certificate, forged peer name, denied path, denied devctl, root mapping,
# oversized message, malformed frames, request flood, second session per peer, handshake flood.
# All refused and logged (B's log and audit file). The malicious peer is tests/tools/evil_peer.c.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
T=/data/home/qnxuser/tether/bin/tether
EV=/data/home/qnxuser/tether/tests/evil-peer
FPB=$(tb "sudo -n $T fingerprint /data/tether/etc/node.crt")
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
tether_start
audit_has() { tb "sudo -n grep -c -- '$1' /data/tether/audit.log" | grep -qv '^0$'; }
evil() { ta "sudo -n $EV $TB_IP 7755 $1 $FPB ${*:2}"; }  # $1: "cert key", then mode and its arguments
A_CERT="/data/tether/etc/node.crt /data/tether/etc/node.key"

echo "== 1. denied path and denied devctl (through the real proxy on A)"
r=$(ta "cat $NET/etc/passwd 2>&1"); echo "$r"; echo "$r" | grep -q 'Permission denied'; check $? "denied path -> EACCES"
audit_has 'path=/etc/passwd result=DENIED'; check $? "...audited"
r=$(ta "/data/tether/bin/demo-client $NET/dev/demo_sensor calibrate 1"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "denied devctl -> EACCES"
audit_has 'devctl 0x80040564 not in devctl_allow'; check $? "...audited"

echo "== 2. one session per peer: a second connection with A's certificate is refused while A's proxy is connected"
r=$(evil "$A_CERT" hello); echo "$r"
echo "$r" | grep -q 'already has a session' && echo "$r" | grep -q 'connection closed by the server'
check $? "a second session for qnxqemu-a is refused with an ERROR that says why"
audit_has 'peer=qnxqemu-a op=connect .*DENIED:.*peer already has a session'; check $? "...audited"
r=$(ta "cat $NET/data/share/hello.txt"); [ "$r" = "hello from node B" ]; check $? "the existing session keeps working"
ta 'sudo -n slay -f -Q tetherd; sleep 1'

echo "== 3. unknown certificate and forged identity (A's proxy stopped: one session per peer)"
ta "rm -rf /tmp/rogue; $T keygen qnxqemu-a /tmp/rogue >/dev/null"   # same name as A, different key
r=$(evil "/tmp/rogue/node.crt /tmp/rogue/node.key" hello); echo "$r"
echo "$r" | grep -qE 'handshake refused|connection closed'; check $? "a certificate that is not pinned is refused, even with CN=qnxqemu-a"
audit_has 'op=connect.*DENIED'; check $? "...audited as a refused connection"
r=$(evil "$A_CERT" forge root); echo "$r"
echo "$r" | grep -q "accepted by node 'qnxqemu-b'"; check $? "A's real certificate with a HELLO claiming 'root' is accepted..."
tb 'grep "claims name" /tmp/tetherd.log | tail -1'
tb 'grep "claims name .root." /tmp/tetherd.log | tail -1' | grep -q 'peer qnxqemu-a: HELLO'; check $? "...but served as peer qnxqemu-a: the claimed name is only logged"

echo "== 4. malformed and oversized frames from a valid peer: refused, connection closed"
for m in oversize badpath badtype nohello; do
    sleep 0.3   # the previous session's worker exits before the next one (one session per peer)
    r=$(evil "$A_CERT" "$m"); echo "$r"
    echo "$r" | grep -q 'result: .* -> connection closed by the server'; check $? "$m: the exporter closes the connection"
done
tb 'grep -E "malformed|protocol error|before HELLO|unexpected message" /tmp/tetherd.log | tail -4'
audit_has 'op=IO path=- result=DENIED:.*length over the limit' || tb "grep -c 'length over the limit' /tmp/tetherd.log" | grep -qv '^0$'
check $? "the oversized header is logged (length over the limit)"
audit_has 'op=OPEN path=- result=DENIED:.*illegal path'; check $? "the '..' path is audited as an illegal path"
ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'"
wait_link_up 10
r=$(ta "cat $NET/data/share/hello.txt"); [ "$r" = "hello from node B" ]; check $? "the real proxy on A connects and works afterwards"

echo "== 5. request flood (exporter restarted with limits.rate_per_s 500)"
tb "sudo -n sed 's/rate_per_s: [0-9]*/rate_per_s: 500/' $POLICY > /tmp/flood.yaml; grep -o 'rate_per_s: [0-9]*' /tmp/flood.yaml"
ta 'sudo -n slay -f -Q tetherd'
tb "sudo -n slay -f -Q tetherd; sleep 0.5; sudo -n sh -c 'nohup on -u tether $EXPORTER_ABILITIES $TETHERD -c /tmp/flood.yaml > /tmp/tetherd.log 2>&1 &'; sleep 0.7"
r=$(evil "$A_CERT" flood 5000); echo "$r"
again=$(echo "$r" | sed -n 's/.*EAGAIN=\([0-9]*\).*/\1/p'); ok=$(echo "$r" | sed -n 's/.* ok=\([0-9]*\).*/\1/p')
lost=$(echo "$r" | sed -n 's/.*unanswered=\([0-9]*\).*/\1/p')
[ "${again:-0}" -gt 0 ] && [ "${ok:-0}" -gt 0 ] && [ "$((ok + again))" = 5000 ] && [ "${lost:-1}" = 0 ]
check $? "a flood of 5000 requests is limited and every request is answered: ok=$ok, EAGAIN=$again"
audit_has 'detail=rate limit'; check $? "...the rate limit is audited"
tb 'grep "rate-limited" /tmp/tetherd.log | tail -1'
ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'"
wait_link_up 10
r=$(ta "cat $NET/data/share/hello.txt"); [ "$r" = "hello from node B" ]; check $? "the real proxy on A is served normally after the flood"
tb 'rm -f /tmp/flood.yaml'

echo "== 6. connection flood without TLS: at most 8 pending handshakes, the authenticated peer keeps working"
ta "python3 tether/tests/tt.py hold-tcp 40 $TB_IP 7755 3 > /tmp/hold.out 2>&1 &
    sleep 1.5; cat $NET/data/share/hello.txt > /tmp/during.out 2>&1; echo during_rc=\$?" | tee "$SCRATCH/during"
n=$(tb "sudo -n pidin -F '%N' | grep -c tetherd"); echo "tetherd processes on B during the flood: $n"
sleep 2.5
ta 'cat /tmp/hold.out /tmp/during.out; rm -f /tmp/hold.out /tmp/during.out' | tee "$SCRATCH/hold"
grep -q 'connected=40 connect_failed=0 closed_by_server=32 kept_open=8' "$SCRATCH/hold"
check $? "of 40 idle connections B keeps 8 in the handshake and closes 32 at once"
[ "$n" -ge 2 ] && [ "$n" -le 10 ]; check $? "B runs at most 1 listener + 8 handshake workers + 1 session ($n processes)"
grep -q 'during_rc=0' "$SCRATCH/during" && grep -q 'hello from node B' "$SCRATCH/hold"; check $? "A's authenticated session is served during the flood"
audit_has 'op=connect .*DENIED:.*too many pending handshakes'; check $? "...the refused connections are audited"
tb 'grep "handshakes already pending" /tmp/tetherd.log | tail -1'

echo "== 7. root mapping"
r=$(tb "sudo -n sed 's/map_user: tether_a/map_user: root/' $POLICY > /tmp/rootmap.yaml; $T check-policy /tmp/rootmap.yaml 2>&1; echo exit=\$?"); echo "$r"
echo "$r" | grep -q 'maps the peer to root' && echo "$r" | grep -q 'exit=1'; check $? "a policy mapping a peer to root is rejected"
tb "grep -q '^toor:' /etc/passwd || echo 'toor:x:0:0:uid 0 alias:/:/bin/false' | sudo -n tee -a /etc/passwd >/dev/null
    sudo -n sed 's/map_user: tether_a/map_user: toor/' $POLICY > /tmp/toormap.yaml"
tether_stop
tb "sudo -n sh -c 'nohup $TETHERD -c /tmp/toormap.yaml > /tmp/toor.log 2>&1 &'; sleep 0.7"
ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c $POLICY > /tmp/tetherd.log 2>&1 &'; sleep 2"
r=$(ta "python3 tether/tests/tt.py time-open $NET/data/share/hello.txt"); echo "$r"
tb 'grep "uid or gid 0" /tmp/toor.log | tail -1' | tee "$SCRATCH/t"
grep -q 'refusing (root is never forwarded)' "$SCRATCH/t" && ! echo "$r" | grep -q '^ok'
check $? "a map_user that is uid 0 under another name (toor) is refused at run time, even with a root listener"
tether_stop
tb "sudo -n sed -i '/^toor:/d' /etc/passwd; rm -f /tmp/toormap.yaml /tmp/rootmap.yaml; grep -c '^toor:' /etc/passwd"
ta 'rm -rf /tmp/rogue'
finish
