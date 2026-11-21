#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/check_evidence_map.py: the real docs/EVIDENCE_MAP.md passes, and each kind of
# drift (wrong function, missing file, missing test, wrong evidence pairing, invented excerpt, a folder
# without QNX evidence, broken row) is caught.
set -u
cd "$(dirname "$0")/../.." || exit 1
chk() { python3 -I scripts/check_evidence_map.py "$@"; }
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if out=$(chk); then ok "docs/EVIDENCE_MAP.md passes ($out)"; else no "docs/EVIDENCE_MAP.md: $out"; fi

hdr='<!-- map:begin -->
| # | QNX feature | Code | Test | Evidence | Excerpt |
|---|---|---|---|---|---|'
good='| 1 | resmgr attach | `src/tetherd/proxy.c` `proxy_start()` | `tests/qnx/M3.1.sh` §2 | `evidence/M3.1/` | `PASS: cat of a file that exists only on B` |'
mk() { printf '%s\n%s\n<!-- map:end -->\n' "$hdr" "$1" > "$tmp/m.md"; }

mk "$good"
if chk "$tmp/m.md" > /dev/null; then ok "a correct row passes"; else no "a correct row fails"; fi

expect_fail() { # name row expected-text
    mk "$2"
    local o
    if o=$(chk "$tmp/m.md"); then no "$1 is not caught"
    elif grep -qF "$3" <<< "$o"; then ok "$1 is caught"
    else no "$1: unexpected message: $o"; fi
}
expect_fail "a function the file does not define" "${good/proxy_start()/proxy_begin()}" "does not define proxy_begin()"
expect_fail "a missing code file" "${good/proxy.c/proxi.c}" "code file src/tetherd/proxi.c does not exist"
expect_fail "a missing test" "${good/M3.1.sh/M9.9.sh}" "test tests/qnx/M9.9.sh does not exist"
expect_fail "a test paired with another test's evidence" "${good/M3.1.sh/M3.2.sh}" "writes evidence/M3.2/"
expect_fail "an invented excerpt" "${good/exists only on B/exists only on C}" "excerpt not found"
expect_fail "a host-only evidence folder" "${good/evidence\/M3.1\//evidence/M2.1/}" "no uname-target file"
expect_fail "a row without a function" "${good/ \`proxy_start()\`/}" "no function named"
expect_fail "a row with a missing cell" "${good/| \`evidence\/M3.1\/\` /}" "has 5 cells"
expect_fail "an excerpt outside the named section" "${good/§2/§3}" "not in section 3"
expect_fail "a section that does not exist" "${good/§2/§9}" "has no section '== 9.'"
tls='| 1 | tls | `src/tetherd/tls.c` `tls_ctx_new()` | `tests/qnx/M4.1.sh` §2-3 | `evidence/M4.1/` | `PASS: a TLS 1.2 client gets a protocol-version alert` |'
mk "$tls"
if chk "$tmp/m.md" > /dev/null; then ok "a range mark (§2-3) matches the section headed '== 2-3.'"; else no "range mark §2-3 fails"; fi
mk "${tls/§2-3/§3}"
if chk "$tmp/m.md" > /dev/null; then ok "§3 matches the section headed '== 2-3.'"; else no "§3 inside '== 2-3.' fails"; fi
printf 'no table\n' > "$tmp/m.md"
if o=$(chk "$tmp/m.md"); then no "an empty map is not caught"; elif grep -qF "no rows" <<< "$o"; then ok "an empty map is caught"; else no "empty map: $o"; fi

echo "test_evidence_map: $pass passed, $fail failed"
[ "$fail" = 0 ]
