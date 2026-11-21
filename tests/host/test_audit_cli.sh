#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# tether audit (host build): --tail N, --denied, --peer, a file over the 1 MiB read window, --follow with
# appends and truncation, and the error messages for a policy without audit.file or an unreadable file.
set -u
cd "$(dirname "$0")/../.." || exit 1
make -s -f mk/host.mk build/host/tether || exit 1
T=build/host/tether
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fails=0
ok() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }

sed "s|^audit: .*|audit: { file: $tmp/audit.log }|" config/policy-node-b.yaml >"$tmp/p.yaml"
rec() {  # rec <i> <peer> <denied 0|1>
    if [ "$3" = 1 ]; then r="DENIED:Permission denied"; else r=ok; fi
    printf '2026-11-21T10:00:00.%03dZ peer=%s op=open path=/data/share/f%d result=%s dur_us=%d\n' "$(($1 % 1000))" "$2" "$1" "$r" "$1"
}
for i in $(seq 1 300); do
    if [ $((i % 10)) = 0 ]; then rec "$i" qnxqemu-c 1; else rec "$i" qnxqemu-a 0; fi
done >"$tmp/audit.log"

out=$($T audit -c "$tmp/p.yaml"); [ "$(echo "$out" | wc -l)" = 20 ] && echo "$out" | tail -1 | grep -q 'path=/data/share/f300 '
ok $? "default prints the last 20 records, newest last"
out=$($T audit -c "$tmp/p.yaml" --tail 3); [ "$(echo "$out" | sed 's/.*path=\([^ ]*\).*/\1/' | tr '\n' ' ')" = "/data/share/f298 /data/share/f299 /data/share/f300 " ]
ok $? "--tail 3 prints exactly the last three"
out=$($T audit -c "$tmp/p.yaml" --denied --tail 500); [ "$(echo "$out" | wc -l)" = 30 ] && ! echo "$out" | grep -qv 'result=DENIED:'
ok $? "--denied prints only the 30 denials"
out=$($T audit -c "$tmp/p.yaml" --peer qnxqemu-c --tail 2); [ "$(echo "$out" | grep -c 'peer=qnxqemu-c ')" = 2 ] && [ "$(echo "$out" | wc -l)" = 2 ]
ok $? "--peer filters by the authenticated peer name"
$T audit -c "$tmp/p.yaml" --tail 0 >/dev/null 2>&1; [ $? = 2 ]; ok $? "--tail 0 is a usage error (exit 2)"
$T audit -c "$tmp/p.yaml" --bogus >/dev/null 2>&1; [ $? = 2 ]; ok $? "an unknown option is a usage error (exit 2)"

# A file over the 1 MiB window: only the tail is read and the partial first line is skipped.
for i in $(seq 1 12000); do rec "$i" qnxqemu-a 0; done >"$tmp/audit.log"
sz=$(stat -c %s "$tmp/audit.log")
out=$($T audit -c "$tmp/p.yaml" --tail 500); n=$(echo "$out" | wc -l)
[ "$sz" -gt 1048576 ] && [ "$n" = 500 ] && echo "$out" | tail -1 | grep -q 'f12000 ' && ! echo "$out" | grep -qv '^2026-11-21T'
ok $? "a ${sz}-byte file: last 500 whole records only"

# --follow: new records appear, a truncated file is read again from the top.
: >"$tmp/audit.log"
$T audit -c "$tmp/p.yaml" --follow >"$tmp/follow.out" &
pid=$!
sleep 0.5; rec 1 qnxqemu-a 0 >>"$tmp/audit.log"; rec 2 qnxqemu-a 1 >>"$tmp/audit.log"
sleep 0.6; : >"$tmp/audit.log"; sleep 0.5; rec 3 qnxqemu-a 0 >>"$tmp/audit.log"
sleep 0.6; kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
[ "$(sed 's/.*path=\([^ ]*\).*/\1/' "$tmp/follow.out" | tr '\n' ' ')" = "/data/share/f1 /data/share/f2 /data/share/f3 " ]
ok $? "--follow prints appended records and continues after truncation"

sed '/^audit:/d' config/policy-node-b.yaml >"$tmp/noaudit.yaml"
out=$($T audit -c "$tmp/noaudit.yaml" 2>&1); rc=$?
[ "$rc" = 1 ] && echo "$out" | grep -q 'has no audit.file' && echo "$out" | grep -q 'fix:'; ok $? "no audit.file: exit 1 with a fix"
sed "s|^audit: .*|audit: { file: $tmp/missing.log }|" config/policy-node-b.yaml >"$tmp/missing.yaml"
out=$($T audit -c "$tmp/missing.yaml" 2>&1); rc=$?
[ "$rc" = 1 ] && echo "$out" | grep -q 'cannot read' && echo "$out" | grep -q 'fix:'; ok $? "unreadable file: exit 1 with a fix"
echo "audit-cli: $fails failure(s)"
exit "$fails"
