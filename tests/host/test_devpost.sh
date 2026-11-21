#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/check_devpost.py: the real docs/DEVPOST.md passes, and each kind of drift (too
# long, a URL not in docs/SOURCES.md, a measured number without an evidence file, a number the named file
# does not contain, a named evidence file that does not exist) is caught.
set -u
cd "$(dirname "$0")/../.." || exit 1
chk() { python3 -I scripts/check_devpost.py "$@"; }
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if out=$(chk); then ok "docs/DEVPOST.md passes ($out)"; else no "docs/DEVPOST.md: $out"; fi

good='# Tether

QNX 8.0 removed Qnet ([notice](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/networking.html)).

A silent link cut is detected in 518.2-581.0 ms and 64 KiB reads run at 20.8 MiB/s
(`evidence/M5.4/bench/summary.txt`; QEMU, not representative).

Plain prose without numbers needs no evidence.'
printf '%s\n' "$good" > "$tmp/g.md"
if o=$(chk "$tmp/g.md"); then ok "a correct document passes"; else no "a correct document fails: $o"; fi

expect_fail() { # name document expected-text
    printf '%s\n' "$2" > "$tmp/d.md"
    local o
    if o=$(chk "$tmp/d.md"); then no "$1 is not caught"
    elif grep -qF "$3" <<< "$o"; then ok "$1 is caught"
    else no "$1: unexpected message: $o"; fi
}
expect_fail "a URL missing from docs/SOURCES.md" "${good/relnotes8.0/relnotes9.9}" "not listed in docs/SOURCES.md"
expect_fail "a number the evidence file does not contain" "${good/581.0 ms/580.0 ms}" "580.0 ms"
expect_fail "a measured number without an evidence file" "${good/(\`evidence\/M5.4\/bench\/summary.txt\`; /(}" "names no evidence file"
expect_fail "an evidence file that does not exist" "${good/summary.txt/summery.txt}" "does not exist"
long="$good"$'\n\n'"$(for _ in $(seq 1 600); do printf 'word '; done)"
expect_fail "a document over 600 words" "$long" "over the 600-word limit"

echo "devpost-check: $pass passed, $fail failed"
[ "$fail" = 0 ]
