#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# AUDIT.3 security policy on/off (M7.2): each action the policy blocks is shown to succeed with the security
# policy OFF and to fail with it ON, on the same nodes with the same tetherd binary (checksums recorded).
#   0. precondition: no policy pushed since boot (no /proc/boot/secpol.bin, `on -T` cannot open a policy).
#      A pushed policy stays active until the node reboots, so run this right after a boot:
#      make verify-qnx TESTS=AUDIT.3 (before M7.2, which pushes the policy).
#   1. OFF, everything started by root (the strongest case for the policy):
#      a. A's tetherd with an extra peer `rogue` attaches /net/rogue;
#      b. B's tetherd with a peer mapped to qnxuser (uid 1000) serves A as uid 1000;
#      c. B's tetherd exports a local service /dev/demo_secret that policy.yaml lists by mistake: A reads it.
#   2. config/secpol/tether.pol (build/x86_64/etc/tether-secpol.bin) pushed on both nodes.
#   3. ON, the same commands with the policy's types (on -T): a, b and c are refused; the service in c runs
#      as type secret_t, and works on B for its own client type.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
SECPOL_BIN=build/x86_64/etc/tether-secpol.bin
D=/data/tether
tether_stop

stop_all() {
    ta 'sudo -n slay -f -Q tetherd >/dev/null 2>&1; true'
    tb 'sudo -n slay -f -Q tetherd >/dev/null 2>&1; sudo -n slay -f -Q demo-sensor >/dev/null 2>&1; true'
    sleep 0.5
}
start_b() {  # start_b <launch prefix> <policy file>: demo sensor plus B's exporter
    tb "sudo -n sh -c 'nohup $D/bin/demo-sensor > /tmp/sensor.log 2>&1 &'
        sudo -n sh -c 'nohup $1 $TETHERD -c $2 > /tmp/tetherd.log 2>&1 &'; sleep 0.7; tail -1 /tmp/tetherd.log"
}
start_a() {  # start_a <launch prefix> [policy]: A's proxy; waits for the link
    ta "sudo -n sh -c 'nohup $1 $TETHERD -c ${2:-$POLICY} > /tmp/tetherd.log 2>&1 &'
        i=0; while [ \$i -lt 30 ] && ! grep -q 'link up' /tmp/tetherd.log; do sleep 0.1; i=\$((i+1)); done; tail -1 /tmp/tetherd.log"
}
put() {  # put <a|b> <local file> <remote path>: install a generated policy (owner tether, 0644)
    local ip=$TA_IP; [ "$1" = b ] && ip=$TB_IP
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS "$2" "qnxuser@$ip:/tmp/audit3.yaml"
    t"$1" "sudo -n cp /tmp/audit3.yaml $3 && sudo -n chown 900:900 $3 && sudo -n chmod 0644 $3 && rm -f /tmp/audit3.yaml &&
        sudo -n $D/bin/tether check-policy $3 | head -1"
}
uids_of() { tb "sudo -n pidin -f 'a_nU' 2>/dev/null" | awk '$3 ~ /tetherd$/ {print $4}' | sort -u | tr '\n' ' '; }

echo "== 0. precondition: no security policy active since boot"
for n in a b; do
    r=$(t$n "uname -n; ls /proc/boot/secpol.bin 2>&1; sudo -n on -T tetherd_proxy_t true 2>&1; echo on-T-exit=\$?; cksum $TETHERD")
    echo "$r"
    echo "$r" | grep -q 'secpol.bin: No such file' && echo "$r" | grep -q 'Unable to open policy file' && echo "$r" | grep -q 'on-T-exit=1'
    check $? "node $n: no policy pushed (no /proc/boot/secpol.bin, on -T cannot open a policy). If this fails, reboot the nodes first"
    echo "$r" | awk '/tetherd$/ {print $1, $2}' > "$SCRATCH/cksum-$n-before.txt"
done
# shellcheck disable=SC2154  # fails is set by tests/qnx/lib.sh
[ "$fails" = 0 ] || finish

# Policies with the three mistakes (generated from the node_setup policies).
fp=$(sed -n 's/.*cert_fingerprint: "\([^"]*\)".*/\1/p' logs/policy-b.yaml | head -1)
awk -v fp="$fp" '/^heartbeat:/ && !done { print "  rogue: { address: \"192.0.2.1:7755\", cert_fingerprint: \"" fp "\", timeout_ms: 500 }"; done = 1 } { print }' \
    logs/policy-a.yaml > "$SCRATCH/policy-rogue.yaml"
sed 's|map_user: tether_a|map_user: qnxuser|' logs/policy-b.yaml > "$SCRATCH/policy-qnxuser.yaml"
sed 's|^limits:|  - path: /dev/demo_secret\n    ops: [open, read, stat]\n    peers: [qnxqemu-a]\nlimits:|' logs/policy-b.yaml > "$SCRATCH/policy-secret.yaml"
grep -n 'rogue' "$SCRATCH/policy-rogue.yaml"; grep -n map_user "$SCRATCH/policy-qnxuser.yaml"; grep -n -A2 demo_secret "$SCRATCH/policy-secret.yaml"
put a "$SCRATCH/policy-rogue.yaml" $D/etc/policy-rogue.yaml
put b "$SCRATCH/policy-qnxuser.yaml" $D/etc/policy-qnxuser.yaml
put b "$SCRATCH/policy-secret.yaml" $D/etc/policy-secret.yaml

echo "== 1. policy OFF (root, no type)"
echo "-- a. extra peer: attach /net/rogue"
r=$(ta "sudo -n sh -c 'nohup $TETHERD -c $D/etc/policy-rogue.yaml > /tmp/rogue.log 2>&1 &'; sleep 1; grep -E 'attached|cannot attach' /tmp/rogue.log; test -d /net/rogue; echo rogue-dir=\$?")
echo "$r"
echo "$r" | grep -q 'rogue-dir=0'; check $? "OFF a: root tetherd attaches /net/rogue"
ta 'sudo -n slay -f -Q tetherd; true'; sleep 0.5
echo "-- b. peer mapped to qnxuser (uid 1000)"
stop_all
start_b "" "$D/etc/policy-qnxuser.yaml"
start_a "on -u tether -A nonroot,allow,pathspace"
r=$(ta "head -c 16 $NET/dev/zero | wc -c"); echo "A read: $r bytes"
l=$(tb "grep 'qnxuser' /tmp/tetherd.log | tail -2"); echo "B: $l"; u=$(uids_of); echo "uids of B's tetherd processes: $u"
[ "$(echo "$r" | tr -d ' ')" = 16 ] && echo "$u" | grep -qw 1000
check $? "OFF b: root tetherd serves the peer as uid 1000 (A reads 16 bytes, a tetherd worker runs as 1000)"
echo "-- c. a local service exported by mistake"
stop_all
tb "sudo -n sh -c 'nohup $D/bin/demo-sensor -n demo_secret -m 0666 > /tmp/secret.log 2>&1 &'"
start_b "" "$D/etc/policy-secret.yaml"
start_a "on -u tether -A nonroot,allow,pathspace"
r=$(ta "head -c 40 $NET/dev/demo_secret 2>&1; echo"); echo "A over Tether: $r"
echo "$r" | grep -q 'demo_sensor seq='; check $? "OFF c: A reads /net/qnxqemu-b/dev/demo_secret"
stop_all

echo "== 2. push the security policy on both nodes"
for n in a b; do
    ip=$TA_IP; [ $n = b ] && ip=$TB_IP
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS "$SECPOL_BIN" "qnxuser@$ip:/tmp/tether-secpol.bin"
    out=$(t$n "sudo -n cp /tmp/tether-secpol.bin $D/secpol.bin && sudo -n chmod 0444 $D/secpol.bin &&
        sudo -n secpolpush $D/secpol.bin && sudo -n ln -sP $D/secpol.bin /proc/boot/secpol.bin && ls -l /proc/boot/secpol.bin; echo push=\$?")
    echo "node $n: $out"
    echo "$out" | grep -q '^push=0$'; check $? "node $n: secpolpush of config/secpol/tether.pol succeeds"
done

echo "== 3. policy ON (same commands, with the policy's types)"
echo "-- a. extra peer: attach /net/rogue"
r=$(ta "sudo -n on -T tetherd_proxy_t $TETHERD -c $D/etc/policy-rogue.yaml 2>&1; echo exit=\$?; test -e /net/rogue; echo rogue-dir=\$?")
echo "$r" | tail -3
echo "$r" | grep -q 'cannot attach /net/rogue' && echo "$r" | grep -q 'exit=1' && echo "$r" | grep -q 'rogue-dir=1'
check $? "ON a: root tetherd typed tetherd_proxy_t cannot attach /net/rogue (exit 1, no /net/rogue)"
echo "-- b. peer mapped to qnxuser (uid 1000)"
stop_all
start_b "on -T tetherd_exp_t" "$D/etc/policy-qnxuser.yaml"
start_a "on -T tetherd_proxy_t -u tether"
r=$(ta "head -c 16 $NET/dev/zero 2>&1 | wc -c"); echo "A read: $r bytes"
l=$(tb "grep 'cannot switch to user qnxuser' /tmp/tetherd.log | tail -1"); echo "B: $l"; u=$(uids_of); echo "uids of B's tetherd processes: $u"
echo "$l" | grep -q 'failed' && ! echo "$u" | grep -qw 1000 && [ "$(echo "$r" | tr -d ' ')" != 16 ]
check $? "ON b: root tetherd typed tetherd_exp_t cannot switch to uid 1000 (refused, A gets no data, no process as 1000)"
echo "-- c. a local service exported by mistake, now typed secret_t"
stop_all
tb "sudo -n sh -c 'nohup on -T secret_t -u 21:21 $D/bin/demo-sensor -n demo_secret -m 0666 > /tmp/secret.log 2>&1 &'"
start_b "on -T tetherd_exp_t -u tether" "$D/etc/policy-secret.yaml"
start_a "on -T tetherd_proxy_t -u tether"
r=$(tb "sudo -n on -T secret_client_t -u 1000 head -c 40 /dev/demo_secret 2>&1"); echo "B, secret_client_t: $r"
echo "$r" | grep -q 'demo_sensor seq='; check $? "ON c: on B the service works for its own client type"
r=$(ta "head -c 40 $NET/dev/demo_secret 2>&1; echo"); echo "A over Tether: $r"
echo "$r" | grep -q 'Operation not permitted' && ! echo "$r" | grep -q 'demo_sensor seq='
check $? "ON c: A's read of /net/qnxqemu-b/dev/demo_secret is refused by B's security policy (EPERM), no data"
stop_all

echo "== same build"
for n in a b; do
    t$n "cksum $TETHERD" | awk '{print $1, $2}' > "$SCRATCH/cksum-$n-after.txt"
    echo "node $n tetherd cksum before: $(cat "$SCRATCH/cksum-$n-before.txt") after: $(cat "$SCRATCH/cksum-$n-after.txt")"
    [ -s "$SCRATCH/cksum-$n-before.txt" ] && cmp -s "$SCRATCH/cksum-$n-before.txt" "$SCRATCH/cksum-$n-after.txt"
    check $? "node $n: the same tetherd binary in the OFF and ON runs"
done
tb "sudo -n rm -f $D/etc/policy-secret.yaml $D/etc/policy-qnxuser.yaml"; ta "sudo -n rm -f $D/etc/policy-rogue.yaml"
echo "note: the pushed policy stays active until the nodes reboot (it does not affect untyped processes)"
finish
