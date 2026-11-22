#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/check_demo_script.py: the real docs/DEMO_SCRIPT.md passes against the last passing
# QNX run (evidence/M8.3/output.txt), and drift is caught: a command that was never run, a scene without a
# demo/ script, a terminal scene without commands section, a timeline of 2:55 or more, or a gap in it.
set -u
cd "$(dirname "$0")/../.." || exit 1
chk() { python3 -I scripts/check_demo_script.py "$@"; }
pass=0
fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if out=$(chk); then ok "docs/DEMO_SCRIPT.md passes ($out)"; else no "docs/DEMO_SCRIPT.md: $out"; fi

printf '%s\n' '
node-a$ uname -a
node-b$ cat /x
node-a$ ping 10.0.0.2 sha256:abc
' > "$tmp/run.txt"
good='| Time | Scene | Show | Caption |
|---|---|---|---|
| 0:00-0:10 | opening | t | c |
| 0:10-2:45 | 01-nodes | t | c |

Scene 01-nodes: `demo/01-nodes.sh`
```
node-a$ uname -a
node-b$ cat /x
node-a$ ping <ip-b> <fp-b>
```'
printf '%s\n' "$good" > "$tmp/g.md"
if o=$(chk "$tmp/g.md" "$tmp/run.txt"); then ok "a correct script passes"; else no "a correct script fails: $o"; fi

expect_fail() { # name document expected-text
    printf '%s\n' "$2" > "$tmp/d.md"
    local o
    if o=$(chk "$tmp/d.md" "$tmp/run.txt"); then no "$1 is not caught"
    elif grep -qF "$3" <<< "$o"; then ok "$1 is caught"
    else no "$1: unexpected message: $o"; fi
}
expect_fail "a command that was never run" "${good/cat \/x/cat \/y}" "not in the recorded run"
expect_fail "a scene without a demo/ script" "${good//01-nodes/09-nothing}" "there is no demo/09-nothing.sh"
expect_fail "a terminal scene without a commands section" "${good/Scene 01-nodes: \`demo\/01-nodes.sh\`/}" "has no 'Scene 01-nodes"
expect_fail "a timeline over 3:00" "${good/0:10-2:45/0:10-3:05}" "ends at 3:05"
expect_fail "a timeline of 2:55" "${good/0:10-2:45/0:10-2:55}" "ends at 2:55"
expect_fail "a gap in the timeline" "${good/0:10-2:45/0:12-2:45}" "starts at 0:12"
expect_fail "a scene without commands" "${good//node-/x-}" "lists no commands"

echo "demo-script-check: $pass passed, $fail failed"
[ "$fail" = 0 ]
