#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M4.1 TLS 1.3 with mutual certificate authentication and pinned fingerprints; tether keygen.
#   1. tether keygen on the node: Ed25519 key mode 0600, CN = node name, notBefore backdated 24 h,
#      printed fingerprint equals OpenSSL's, an existing key is never overwritten.
#   2. B's listener speaks only TLS 1.3 (a TLS 1.2 client is refused) and requires a client certificate.
#   3. A pinned client certificate is accepted (the peer name comes from the certificate).
#   4. A's proxy refuses a server whose certificate is not the pinned one (no link, EHOSTDOWN, reason shown).
#   5. No key material in any log.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -3
TETHER=/data/tether/bin/tether
audit_has() { tb "sudo -n grep -c '$1' /data/tether/audit.log" | grep -qv '^0$'; }

echo "== 1. tether keygen on node A (QNX 8.0, SDK OpenSSL)"
ta "rm -rf /tmp/kg; $TETHER keygen demo-node /tmp/kg 30" | tee "$SCRATCH/kg"
fp_tool=$(sed -n 's/^fingerprint: //p' "$SCRATCH/kg")
ta 'ls -l /tmp/kg/node.key /tmp/kg/node.crt' | tee "$SCRATCH/ls"
grep -q '^-rw------- .*node.key' "$SCRATCH/ls"; check $? "node.key is created with mode 0600"
ta 'openssl pkey -in /tmp/kg/node.key -noout -text 2>/dev/null | head -1' | tee "$SCRATCH/kt"
grep -q 'ED25519 Private-Key' "$SCRATCH/kt"; check $? "the key is Ed25519"
ta 'openssl x509 -in /tmp/kg/node.crt -noout -subject -startdate -enddate' | tee "$SCRATCH/x"
grep -q 'subject=CN = demo-node' "$SCRATCH/x"; check $? "certificate CN is the node name"
nb=$(sed -n 's/^notBefore=//p' "$SCRATCH/x"); na=$(sed -n 's/^notAfter=//p' "$SCRATCH/x")
age_h=$(( ($(date +%s) - $(date -d "$nb" +%s)) / 3600 ))
life_d=$(( ($(date -d "$na" +%s) - $(date -d "$nb" +%s)) / 86400 ))
echo "notBefore is ${age_h} h in the past; validity ${life_d} days from notBefore (30 days + 1 day backdate)"
[ "$age_h" -ge 23 ] && [ "$age_h" -le 25 ]; check $? "notBefore is backdated about 24 h (clock tolerance)"
[ "$life_d" = 31 ]; check $? "notAfter honours the requested 30 days"
fp_ossl=$(ta 'openssl x509 -in /tmp/kg/node.crt -noout -fingerprint -sha256' | sed 's/.*=//; s/://g' | tr 'A-F' 'a-f')
echo "tether: $fp_tool  openssl: sha256:$fp_ossl"
[ -n "$fp_ossl" ] && [ "$fp_tool" = "sha256:$fp_ossl" ]; check $? "tether's fingerprint equals openssl x509 -fingerprint -sha256"
h1=$(ta 'openssl dgst -sha256 -r /tmp/kg/node.key' | cut -d' ' -f1)
r=$(ta "$TETHER keygen demo-node /tmp/kg 2>&1; echo exit=\$?"); echo "$r"
h2=$(ta 'openssl dgst -sha256 -r /tmp/kg/node.key' | cut -d' ' -f1)
echo "$r" | grep -q 'never overwrites' && echo "$r" | grep -q 'exit=1' && [ "$h1" = "$h2" ]
check $? "a second keygen into the same folder refuses and leaves the key unchanged"
r=$(ta "$TETHER fingerprint /tmp/kg/node.crt"); [ "$r" = "$fp_tool" ]; check $? "tether fingerprint prints the same value"

echo "== 2-3. B's listener: TLS 1.3 only, client certificate required, pinned certificate accepted"
tb 'sudo -n sh -c ": > /data/tether/audit.log"'
tether_start >/dev/null
KEY=/data/tether/etc/node.key CRT=/data/tether/etc/node.crt
ta "timeout 5 openssl s_client -connect $TB_IP:7755 -tls1_2 -brief </dev/null 2>&1 | tail -1" | tee "$SCRATCH/t12"
grep -q 'alert protocol version' "$SCRATCH/t12"; check $? "a TLS 1.2 client gets a protocol-version alert"
audit_has 'op=connect .*DENIED.*unsupported protocol'; check $? "...and B audits the refusal"
ta "timeout 5 openssl s_client -connect $TB_IP:7755 -tls1_3 -brief </dev/null 2>&1 | grep -E 'Protocol version|Ciphersuite'" | tee "$SCRATCH/t13"
sleep 0.3
grep -q 'TLSv1.3' "$SCRATCH/t13" && audit_has 'op=connect .*DENIED.*peer did not return a certificate'
check $? "a TLS 1.3 client without a certificate is refused by B (mutual authentication)"
ta "timeout 5 openssl s_client -connect $TB_IP:7755 -tls1_3 -brief </dev/null 2>&1" >/dev/null
ta "sudo -n sh -c 'timeout 5 openssl s_client -connect $TB_IP:7755 -tls1_3 -cert $CRT -key $KEY -brief </dev/null' 2>&1 | grep -E 'Protocol version|Ciphersuite|Peer certificate'" | tee "$SCRATCH/tok"
sleep 0.3
tb 'sudo -n tail -2 /data/tether/audit.log'
grep -q 'Protocol version: TLSv1.3' "$SCRATCH/tok" && grep -q 'Peer certificate: CN = qnxqemu-b' "$SCRATCH/tok" &&
    audit_has "peer=qnxqemu-a op=connect path=- result=ok .*detail=$TA_IP"
check $? "A's pinned certificate is accepted over TLS 1.3; B names the peer from the certificate"
ta "cat $NET/data/share/hello.txt" | grep -q 'hello from node B'; check $? "the proxy link over TLS 1.3 works"

echo "== 4. A's proxy refuses a server that is not the pinned one"
fpa=$(ta "sudo -n $TETHER fingerprint $CRT")
ta "sudo -n cat $POLICY" | sed "s|cert_fingerprint: \"sha256:[0-9a-f]*\"|cert_fingerprint: \"$fpa\"|" >"$SCRATCH/badpin.yaml"
grep cert_fingerprint "$SCRATCH/badpin.yaml"
# shellcheck disable=SC2086
scp -q $SSH_OPTS "$SCRATCH/badpin.yaml" "qnxuser@$TA_IP:/tmp/badpin.yaml"
ta 'sudo -n slay -f -Q tetherd; sleep 0.5; chmod 0644 /tmp/badpin.yaml'
ta "sudo -n sh -c 'nohup on -u tether -A nonroot,allow,pathspace $TETHERD -c /tmp/badpin.yaml > /tmp/tetherd-badpin.log 2>&1 &'; sleep 2"
r=$(ta "cat $NET/data/share/hello.txt 2>&1"); echo "$r"
echo "$r" | grep -q 'Host is down'; check $? "open through a peer with the wrong pin fails with EHOSTDOWN"
ta "cat $NET/.status" | tee "$SCRATCH/st"
grep -q '^state: down' "$SCRATCH/st" && grep -q 'fingerprint is not pinned' "$SCRATCH/st"
check $? "status shows the link down with the reason (fingerprint is not pinned) and the fix"
ta 'sudo -n slay -f -Q tetherd; rm -f /tmp/badpin.yaml'

echo "== 5. no key material in logs"
ta 'cat /tmp/tetherd.log /tmp/tetherd-badpin.log' >"$SCRATCH/logs-a.txt"
tb 'cat /tmp/tetherd.log; sudo -n cat /data/tether/audit.log' >"$SCRATCH/logs-b.txt"
! grep -qi 'PRIVATE KEY\|BEGIN ' "$SCRATCH/logs-a.txt" "$SCRATCH/logs-b.txt"; check $? "no PEM or key material in tetherd logs or the audit file"
rm -f "$SCRATCH/logs-a.txt" "$SCRATCH/logs-b.txt"
ta 'rm -rf /tmp/kg'
tether_stop
finish
