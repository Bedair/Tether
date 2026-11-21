#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/codelab.py check: a doc that matches its code and its transcript passes, and each
# kind of drift (edited excerpt, excerpt of a missing file, changed command, changed expected output, a
# failed run, a block added since the run, an output block without a run block, an unclosed block) is caught.
set -u
cd "$(dirname "$0")/../.." || exit 1
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
F='```'
src=examples/codelab/step1_hello.c
line=$(grep -m1 'iofunc_func_init(' "$src")

mkdoc() { # $1 excerpt line, $2 command, $3 expected output
    printf '# t\n\n<!-- from: %s -->\n%sc\n%s\n%s\n\n<!-- run: target -->\n%ssh\n%s\n%s\n<!-- output -->\n%stext\n%s\n%s\n' \
        "$src" "$F" "$1" "$F" "$F" "$2" "$F" "$F" "$3" "$F" > "$tmp/d.md"
}
mktr() { # $1 command, $2 expected, $3 ok (true/false)
    python3 -I -c 'import json,sys; json.dump({"date": "test", "target": "x", "steps": [{"where": "target",
"command": sys.argv[1], "expected": sys.argv[2], "actual": sys.argv[2], "exit": 0, "ok": sys.argv[3] == "true"}]},
open(sys.argv[4], "w"))' "$1" "$2" "$3" "$tmp/t.json"
}
chk() { python3 -I scripts/codelab.py check "$tmp/d.md" "$tmp/t.json"; }
expect_fail() { # name expected-text
    local o
    if o=$(chk); then no "$1 is not caught"
    elif grep -qF "$2" <<< "$o"; then ok "$1 is caught"
    else no "$1: unexpected message: $o"; fi
}

mkdoc "$line" "echo hi" "hi"; mktr "echo hi" "hi" true
if o=$(chk); then ok "a matching doc and transcript pass ($o)"; else no "a matching doc fails: $o"; fi

mkdoc "${line/NFUNCS/NFUNC}" "echo hi" "hi"
expect_fail "an edited excerpt" "is not in $src verbatim"
mkdoc "${line:4}" "echo hi" "hi"
expect_fail "an excerpt that is only part of a line" "is not in $src verbatim"
mkdoc "$line" "echo hi" "hi"; sed -i "s|from: $src|from: examples/codelab/nope.c|" "$tmp/d.md"
expect_fail "an excerpt of a missing file" "names missing file examples/codelab/nope.c"
mkdoc "$line" "echo hello" "hi"
expect_fail "a command changed since the run" "changed since the last QNX run"
mkdoc "$line" "echo hi" "hello"
expect_fail "an expected output changed since the run" "changed since the last QNX run"
mkdoc "$line" "echo hi" "hi"; mktr "echo hi" "hi" false
expect_fail "a run that did not pass" "gave a different output or exit status"
mktr "echo hi" "hi" true; printf '\n<!-- run: host -->\n%ssh\ntrue\n%s\n' "$F" "$F" >> "$tmp/d.md"
expect_fail "a run block added since the run" "the doc has 2 run blocks, the last run had 1"
printf '# t\n\n<!-- output -->\n%stext\nx\n%s\n' "$F" "$F" > "$tmp/d.md"
expect_fail "an output block without a run block" "output block does not follow a run block"
printf '# t\n\n<!-- run: host -->\n%ssh\ntrue\n' "$F" > "$tmp/d.md"
expect_fail "an unclosed block" "fenced block is not closed"
rm -f "$tmp/t.json"; mkdoc "$line" "echo hi" "hi"
expect_fail "a missing transcript" "no transcript"

echo "== codelab checker: $pass passed, $fail failed"
[ "$fail" = 0 ]
