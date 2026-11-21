#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M6.1 tether CLI on the target: status, ls, ping, keygen, check-policy, audit (and fingerprint).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
T=/data/tether/bin/tether
tether_start >/dev/null

echo "== usage lists every command"
ta "$T 2>&1; echo exit=\$?" | tee "$SCRATCH/usage"
ok=0; for c in status ls ping keygen check-policy audit fingerprint; do grep -q "^  $c" "$SCRATCH/usage" || ok=1; done
[ "$ok" = 0 ] && grep -q 'exit=2' "$SCRATCH/usage"; check $? "tether without a command prints all 7 commands and exits 2"

echo "== status"
ta "$T status" | tee "$SCRATCH/st"
grep -qE '^qnxqemu-b +up ' "$SCRATCH/st"; check $? "tether status shows qnxqemu-b up"
ta "$T status qnxqemu-b" | tee "$SCRATCH/st1" | head -4
diff <(grep -vE '^(state_for_ms|rtt_us|heartbeat|last_outage_ms|reconnect):' "$SCRATCH/st1") \
     <(ta "cat $NET/.status" | grep -vE '^(state_for_ms|rtt_us|heartbeat|last_outage_ms|reconnect):') >/dev/null
check $? "tether status <node> prints the node's .status"

echo "== ls: exactly the exports of B's policy for this peer"
ta "$T ls qnxqemu-b" | tee "$SCRATCH/ls"
got=$(sed -n 's/^  \(\/[^ ]*\) .*/\1/p' "$SCRATCH/ls" | sort | tr '\n' ' ')
want=$(sed -n 's/^  - path: //p' logs/policy-b.yaml | sort | tr '\n' ' ')
echo "ls: $got"; echo "policy: $want"
[ -n "$got" ] && [ "$got" = "$want" ]; check $? "tether ls lists every export of B's policy and nothing else"
grep -qE '^  /dev/demo_sensor +char device' "$SCRATCH/ls" && grep -qE '^  /data/share +directory' "$SCRATCH/ls"; check $? "...with the type of each"

echo "== ping"
ta "$T ping qnxqemu-b 5; echo exit=\$?" | tee "$SCRATCH/ping"
grep -q '5 requests, 5 replies' "$SCRATCH/ping" && grep -q 'exit=0' "$SCRATCH/ping"; check $? "tether ping: 5 replies"
r=$(status_field requests); echo "requests counted by the proxy: $r"
[ "$r" -ge 5 ]; check $? "the pings crossed the link (the proxy counted them)"

echo "== with B's tetherd stopped"
tb 'sudo -n slay -f -Q tetherd'; sleep 1
ta "$T status; $T ping qnxqemu-b 2; echo exit=\$?" | tee "$SCRATCH/down"
grep -qE '^qnxqemu-b +(down|connecting) ' "$SCRATCH/down"; check $? "tether status shows the link down with the last error"
grep -q 'no reply from qnxqemu-b: Host is down after' "$SCRATCH/down" && grep -q 'exit=1' "$SCRATCH/down"
check $? "tether ping reports EHOSTDOWN and exits 1"
r=$(ta "$T ls nosuch 2>&1; echo exit=\$?"); echo "$r"
echo "$r" | grep -q 'fix:' && echo "$r" | grep -q 'exit=1'; check $? "tether ls of an unknown node says how to fix it"

echo "== keygen, fingerprint, check-policy, audit"
r=$(ta "rm -rf /tmp/kg6; $T keygen demo /tmp/kg6 && $T fingerprint /tmp/kg6/node.crt; rm -rf /tmp/kg6"); echo "$r"
fp1=$(echo "$r" | sed -n 's/^fingerprint: //p'); fp2=$(echo "$r" | tail -1)
[ -n "$fp1" ] && [ "$fp1" = "$fp2" ]; check $? "tether keygen and tether fingerprint agree"
ta "sudo -n $T check-policy $POLICY" | tee "$SCRATCH/cp"
grep -q '^policy OK' "$SCRATCH/cp" && grep -q 'at most 64 requests at once' "$SCRATCH/cp"; check $? "tether check-policy validates A's policy and shows the client window"
tb "sudo -n $T audit -c $POLICY --tail 2" | tee "$SCRATCH/au"
[ "$(grep -c ' peer=qnxqemu-a ' "$SCRATCH/au")" = 2 ]; check $? "tether audit --tail 2 on B"
tether_stop
finish
