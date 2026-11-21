#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M7.2 Security-policy confinement of tetherd (QNX 8.0 security policies, config/secpol/tether.pol).
#   1. The compiled policy is pushed on both nodes at run time (secpolpush); untyped processes (the
#      whole quick-start image) keep working.
#   2. tetherd runs typed and non-root with no `on -A` abilities at all: A's proxy as tetherd_proxy_t,
#      B's exporter as tetherd_exp_t (its forked workers inherit the type); unchanged programs on A use
#      /net/qnxqemu-b as before.
#   3. The exporter cannot reach a typed local service (secret_t at /dev/demo_secret) even though B's
#      policy.yaml exports it by mistake; the same export served by an untyped device works (control).
#   4. The proxy may attach only its configured peer's mount point, even when started as root: a policy
#      with an extra peer fails with a message naming the allow_attach rule; untyped root attaches it
#      (control).
#   5. The exporter started as root, typed, can switch only to the uids the security policy lists: a
#      peer mapped to qnxuser (uid 1000) is refused with a message naming the rule; untyped root
#      serves it (control).
# The pushed policy is mutable (secpolcompile -m) and stays until the node reboots; it does not affect
# untyped processes, so the other tests run unchanged (re-run after this one, logs/regress).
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
# start_b <tetherd launch prefix> <policy file>: demo devices plus B's exporter.
start_b() {
    tb "sudo -n sh -c 'nohup $D/bin/demo-sensor > /tmp/sensor.log 2>&1 &'
        sudo -n sh -c 'nohup $1 $TETHERD -c $2 > /tmp/tetherd.log 2>&1 &'; sleep 0.7; tail -1 /tmp/tetherd.log"
}
# start_a <tetherd launch prefix> [policy]: A's proxy; waits for the link.
start_a() {
    ta "sudo -n sh -c 'nohup $1 $TETHERD -c ${2:-$POLICY} > /tmp/tetherd.log 2>&1 &'
        i=0; while [ \$i -lt 30 ] && ! grep -q 'link up' /tmp/tetherd.log; do sleep 0.1; i=\$((i+1)); done; tail -1 /tmp/tetherd.log"
}
# put <a|b> <local file> <remote path>: install a generated policy on a node (owner tether, 0644).
put() {
    local ip=$TA_IP; [ "$1" = b ] && ip=$TB_IP
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS "$2" "qnxuser@$ip:/tmp/m72.yaml"
    t"$1" "sudo -n cp /tmp/m72.yaml $3 && sudo -n chown 900:900 $3 && sudo -n chmod 0644 $3 && rm -f /tmp/m72.yaml &&
        sudo -n $D/bin/tether check-policy $3 | head -1"
}
types_of() { # node(a|b) process-name: "uid type" per process (pidin needs root to show types)
    t"$1" "sudo -n pidin -f 'a_nU' 2>/dev/null" | awk -v n="$2" '$3 ~ n"$" {print $2, $4}' | sort -u
}

echo "== 1. push the security policy on both nodes"
for n in a b; do
    ip=$TA_IP; [ $n = b ] && ip=$TB_IP
    # shellcheck disable=SC2086
    scp -q $SSH_OPTS "$SECPOL_BIN" "qnxuser@$ip:/tmp/tether-secpol.bin"
    # Push from the explicit path first: while an older policy without allow_link rules is active, even
    # root cannot create the /proc/boot/secpol.bin link (measured); `on -T` then reads the policy there.
    out=$(t$n "sudo -n cp /tmp/tether-secpol.bin $D/secpol.bin && sudo -n chmod 0444 $D/secpol.bin &&
        sudo -n secpolpush $D/secpol.bin && { ls -l /proc/boot/secpol.bin 2>/dev/null | grep -q \"$D/secpol.bin\" || { sudo -n rm -f /proc/boot/secpol.bin; sudo -n ln -sP $D/secpol.bin /proc/boot/secpol.bin; }; } &&
        ls -l /proc/boot/secpol.bin; echo push=\$?")
    echo "node $n: $out"
    echo "$out" | grep -q '^push=0$'; check $? "node $n: secpolpush of config/secpol/tether.pol succeeds"
done
r=$(tb 'echo login-ok; ls /dev/zero') ; echo "$r"
echo "$r" | grep -q login-ok && echo "$r" | grep -q /dev/zero; check $? "untyped processes keep working (new SSH login, ls) after the push"
r=$(ta "sudo -n sh -c 'nohup $D/bin/demo-sensor -n m72probe > /tmp/m72probe.log 2>&1 &'; sleep 0.7; head -c 30 /dev/m72probe; echo
    sudo -n ln -sP /dev/zero /tmp/m72link && echo link-ok; sudo -n rm -f /tmp/m72link; sudo -n slay -f -Q demo-sensor; true")
echo "$r"
echo "$r" | grep -q 'demo_sensor seq=' && echo "$r" | grep -q link-ok
check $? "untyped root still attaches a path and creates a procmgr symlink (rules for type default)"

echo "== 2. tetherd typed and non-root, no on -A abilities"
start_b "on -T tetherd_exp_t -u tether" "$POLICY"
start_a "on -T tetherd_proxy_t -u tether"
ta "sudo -n pidin -f 'a_nU' 2>/dev/null | grep -E 'tetherd|type'"
tb "sudo -n pidin -f 'a_nU' 2>/dev/null | grep -E 'tetherd|type'"
ta_t=$(types_of a tetherd); tb_t=$(types_of b tetherd)
echo "A: $ta_t"; echo "B: $tb_t"
[ "$ta_t" = "tetherd_proxy_t 900" ]; check $? "A's proxy runs as uid 900 with type tetherd_proxy_t"
[ "$(echo "$tb_t" | awk '{print $1}' | sort -u)" = tetherd_exp_t ] && ! echo "$tb_t" | grep -qE ' 0$'
check $? "every tetherd process on B has type tetherd_exp_t, none runs as root"
r=$(ta "head -c 300 $NET/dev/demo_sensor; ls $NET/dev; dd if=$NET/dev/zero bs=4096 count=16 2>/dev/null | wc -c")
echo "$r"
echo "$r" | grep -q 'demo_sensor seq=' && echo "$r" | grep -qx 'demo_sensor' && echo "$r" | grep -qE '^ *65536$'
check $? "unchanged programs on A (head, ls, dd) use /net/qnxqemu-b through the typed proxy"
w=$(types_of b tetherd | grep -c ' 901$'); echo "B processes with uid 901: $w"
[ "$w" -ge 1 ]; check $? "B's worker for qnxqemu-a switched to tether_a (901) under the policy's setuid range"

echo "== 3. the exporter cannot reach a typed local service, even if policy.yaml exports it"
sed 's|^limits:|  - path: /dev/demo_secret\n    ops: [open, read, stat]\n    peers: [qnxqemu-a]\nlimits:|' logs/policy-b.yaml > "$SCRATCH/policy-secret.yaml"
grep -A2 demo_secret "$SCRATCH/policy-secret.yaml"
put b "$SCRATCH/policy-secret.yaml" $D/etc/policy-secret.yaml
stop_all
tb "sudo -n sh -c 'nohup on -T secret_t -u 21:21 $D/bin/demo-sensor -n demo_secret -m 0666 > /tmp/secret.log 2>&1 &'"
start_b "on -T tetherd_exp_t -u tether" "$D/etc/policy-secret.yaml"
start_a "on -T tetherd_proxy_t -u tether"
r=$(tb "sudo -n on -T secret_client_t -u 1000 head -c 40 /dev/demo_secret 2>&1"); echo "B, secret_client_t: $r"
echo "$r" | grep -q 'demo_sensor seq='; check $? "on B the service works for its own client type (secret_client_t)"
r=$(ta "head -c 40 $NET/dev/demo_secret 2>&1; echo; echo exit=\$?"); echo "A over Tether: $r"
echo "$r" | grep -q 'Operation not permitted' && ! echo "$r" | grep -q 'demo_sensor seq='
check $? "A's open of /net/qnxqemu-b/dev/demo_secret is refused by B's security policy (EPERM), no data"
a=$(tb "sudo -n grep 'demo_secret' $D/audit.log | tail -1"); echo "audit: $a"
echo "$a" | grep -q 'peer=qnxqemu-a' && echo "$a" | grep -q 'op=open'; check $? "...and B's audit log records the refused open"
r=$(ta "head -c 200 $NET/dev/demo_sensor 2>&1"); echo "$r" | head -1
echo "$r" | grep -q 'demo_sensor seq='; check $? "the other exports keep working on the same link"
# Control: the same export, served by an untyped device, is reachable.
tb "sudo -n slay -f -Q demo-sensor; sleep 0.3; sudo -n sh -c 'nohup $D/bin/demo-sensor > /tmp/sensor.log 2>&1 &
    nohup $D/bin/demo-sensor -n demo_secret -m 0666 > /tmp/secret.log 2>&1 &'; sleep 0.5"
r=$(ta "head -c 40 $NET/dev/demo_secret 2>&1"); echo "control (untyped device): $r"
echo "$r" | grep -q 'demo_sensor seq='; check $? "control: the same export served by an untyped device is read by A (the refusal was the policy)"

echo "== 4. the proxy may attach only its configured peer's mount point, even as root"
stop_all
start_b "on -T tetherd_exp_t -u tether" "$POLICY"
# A distinct, well-formed pin (A's own certificate, from B's policy); nobody answers at 192.0.2.1.
fp=$(sed -n 's/.*cert_fingerprint: "\([^"]*\)".*/\1/p' logs/policy-b.yaml | head -1)
awk -v fp="$fp" '/^heartbeat:/ && !done { print "  rogue: { address: \"192.0.2.1:7755\", cert_fingerprint: \"" fp "\", timeout_ms: 500 }"; done = 1 } { print }' \
    logs/policy-a.yaml > "$SCRATCH/policy-rogue.yaml"
grep -n 'rogue\|qnxqemu-b:' "$SCRATCH/policy-rogue.yaml"
put a "$SCRATCH/policy-rogue.yaml" $D/etc/policy-rogue.yaml
r=$(ta "sudo -n on -T tetherd_proxy_t $TETHERD -c $D/etc/policy-rogue.yaml 2>&1; echo exit=\$?"); echo "$r" | tail -3
echo "$r" | grep -q 'cannot attach /net/rogue' && echo "$r" | grep -q 'exit=1'
check $? "root tetherd with type tetherd_proxy_t cannot attach /net/rogue and exits 1"
echo "$r" | grep -q 'allow_attach tetherd_proxy_t /net/rogue'; check $? "...and the message names the rule to add"
ta 'ls -d /net/rogue 2>&1 | head -1'
ta 'test -e /net/rogue'; [ $? != 0 ]; check $? "/net/rogue does not exist"
ta "sudo -n sh -c 'nohup $TETHERD -c $D/etc/policy-rogue.yaml > /tmp/rogue.log 2>&1 &'; sleep 1; grep attached /tmp/rogue.log"
ta 'test -d /net/rogue'; check $? "control: untyped root tetherd attaches /net/rogue (the refusal was the policy)"
ta 'sudo -n slay -f -Q tetherd; true'; sleep 0.5

echo "== 5. the exporter as root, typed, can switch only to the uids the policy lists"
stop_all
sed 's|map_user: tether_a|map_user: qnxuser|' logs/policy-b.yaml > "$SCRATCH/policy-qnxuser.yaml"
grep map_user "$SCRATCH/policy-qnxuser.yaml"
put b "$SCRATCH/policy-qnxuser.yaml" $D/etc/policy-qnxuser.yaml
start_b "on -T tetherd_exp_t" "$D/etc/policy-qnxuser.yaml"
start_a "on -T tetherd_proxy_t -u tether"
r=$(ta "head -c 16 $NET/dev/zero 2>&1 | od -An -c | head -1; echo exit=\$?"); echo "A: $r"
l=$(tb "grep 'cannot switch to user qnxuser' /tmp/tetherd.log | tail -1"); echo "B: $l"
echo "$l" | grep -q 'setgid failed\|setuid failed\|setgroups failed'; check $? "root tetherd with type tetherd_exp_t cannot switch to qnxuser (uid 1000): refused"
echo "$l" | grep -q 'tetherd_exp_t self:ability'; check $? "...and the message names the policy rule to change"
s=$(ta "cat $NET/.status 2>&1 | head -3"); echo "$s"
[ "$(types_of b tetherd | grep -c ' 1000$')" = 0 ]; check $? "no tetherd process on B runs as uid 1000"
stop_all
start_b "" "$D/etc/policy-qnxuser.yaml"
start_a "on -T tetherd_proxy_t -u tether"
r=$(ta "head -c 16 $NET/dev/zero | wc -c"); echo "control: $r bytes"
[ "$(echo "$r" | tr -d ' ')" = 16 ] && tb "grep -q 'serving as user qnxuser' /tmp/tetherd.log"
check $? "control: untyped root tetherd serves the peer as qnxuser (the refusal was the policy)"

stop_all
tb "sudo -n rm -f $D/etc/policy-secret.yaml $D/etc/policy-qnxuser.yaml"; ta "sudo -n rm -f $D/etc/policy-rogue.yaml"
finish
