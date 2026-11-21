#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M0.6 checks, run ON THE HOST: TLS 1.3 mutual authentication between node A and node B with the SDK's
# OpenSSL (spike/tls_probe.c, built with qcc). Each node makes its own key with the target's openssl;
# keys stay on the node (~/tether-keys, mode 0600); only certificates and fingerprints are exchanged.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
source "$here/scripts/qnxenv.sh"
SP=${SCRATCH:-/tmp}
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails+1)); fi; }

echo "== OpenSSL versions"
echo "SDK headers: $(grep -m1 'define OPENSSL_VERSION_TEXT' "$QNX_TARGET/usr/include/openssl/opensslv.h")"
ls "$QNX_TARGET/x86_64/usr/lib/" | grep -E '^lib(ssl|crypto)\.so\.3$'
ta 'echo "A: $(openssl version)"; ls -l /usr/lib/libssl.so.3* /usr/lib/libcrypto.so.3* 2>/dev/null || find / -name "libssl.so.3*" 2>/dev/null | head -3'
tb 'echo "B: $(openssl version)"'
ta 'openssl list -tls1_3 -cipher-algorithms 2>/dev/null | head -0; openssl ciphers -s -tls1_3 2>/dev/null'

echo "== node keys (generated on each node; private keys never leave it)"
mk='mkdir -p ~/tether-keys && chmod 700 ~/tether-keys && cd ~/tether-keys &&
    [ -f $N.key ] || openssl req -x509 -newkey ed25519 -nodes -days 365 -subj "/CN=$N" -keyout $N.key -out $N.crt 2>/dev/null;
    chmod 600 $N.key; ls -l $N.key $N.crt | sed "s/  */ /g"'
ta "N=qnxqemu-a; $mk"; ta "N=rogue; $mk"; tb "N=qnxqemu-b; $mk"
FA=$(ta 'spike/tls_probe fingerprint ~/tether-keys/qnxqemu-a.crt'); FB=$(tb 'spike/tls_probe fingerprint ~/tether-keys/qnxqemu-b.crt')
FR=$(ta 'spike/tls_probe fingerprint ~/tether-keys/rogue.crt')
echo "A  $FA"; echo "B  $FB"; echo "rogue $FR"
ta 'openssl x509 -in ~/tether-keys/qnxqemu-a.crt -noout -subject -dates -text | grep -E "subject=|not|Public Key Algorithm"'

run() { # $1 = label, $2 = server pin (on B), $3 = client cert name on A, $4 = client pin, $5 = extra client arg
  tb "cd ~/tether-keys && ~/spike/tls_probe server 7760 qnxqemu-b.crt qnxqemu-b.key '$2'" > $SP/m06_s 2>&1 &
  sleep 1
  ta "cd ~/tether-keys && ~/spike/tls_probe client $TB_IP 7760 $3.crt $3.key '$4' $5" > $SP/m06_c 2>&1
  wait
  echo "--- $1"; echo "[client on A]"; cat $SP/m06_c; echo "[server on B]"; cat $SP/m06_s
}

echo "== 1. mutual TLS 1.3 with pinned fingerprints"
run "A <-> B, both pinned" "$FA" qnxqemu-a "$FB" ""
grep -q "client: handshake OK, TLSv1.3" $SP/m06_c && grep -q "server: handshake OK, TLSv1.3" $SP/m06_s &&
  grep -q "peer CN=qnxqemu-b $FB" $SP/m06_c && grep -q "peer CN=qnxqemu-a $FA" $SP/m06_s &&
  grep -q "received 'pong: ping over mutual TLS'" $SP/m06_c
check $? "TLS 1.3 handshake, each side sees the other's pinned certificate, data round trip"

echo "== 2. unknown client certificate (rogue key on A)"
run "rogue client" "$FA" rogue "$FB" ""
grep -q "REJECTED: fingerprint $FR" $SP/m06_s && ! grep -q "received" $SP/m06_c; check $? "server refuses a certificate it has not pinned"

echo "== 3. client pins the wrong server fingerprint"
run "wrong pin on client" "$FA" qnxqemu-a "$FR" ""
grep -q "REJECTED" $SP/m06_c && grep -q "handshake REFUSED" $SP/m06_c; check $? "client refuses a server whose fingerprint does not match"

echo "== 4. TLS 1.2 client"
run "TLS 1.2 only client" "$FA" qnxqemu-a "$FB" tls12
grep -q "handshake REFUSED" $SP/m06_c && grep -q "handshake REFUSED" $SP/m06_s; check $? "server accepts TLS 1.3 only"

echo "== 5. key files"
ta 'ls -l ~/tether-keys/*.key' | awk '{print $1, $NF}'
[ "$(ta 'ls -l ~/tether-keys/qnxqemu-a.key' | cut -c1-10)" = "-rw-------" ]; check $? "private key mode 0600"
echo "== result: $fails failure(s)"
exit $fails
