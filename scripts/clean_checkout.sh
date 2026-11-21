#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M8.4 clean-checkout test: clone the committed HEAD into a fresh folder and, from there only,
#   1. licence scan: LICENSE is Apache-2.0, NOTICE exists, every C/header/shell/Python file carries
#      "SPDX-License-Identifier: Apache-2.0", and no file names another licence
#   2. secret and SDK-file scan over the whole history: scripts/prepush_check.sh --range HEAD (private keys,
#      key/licence files, QNX SDK paths and copyright headers, ELF binaries, files over 5 MB; it also runs
#      make verify-host in the clone)
#   3. personal-data scan: no e-mail address other than placeholders and noreply addresses, in the files
#      and in the commit metadata
#   4. the README quickstart, command by command as written (both nodes booted): the host block, then the
#      "On node A" block over SSH, with the time taken
# Usage: scripts/clean_checkout.sh [OUT_DIR]   (default logs/clean-checkout; the evidence copy is made by
# scripts/evrun.sh, see evidence/M8.4/commands.txt). Exit 0 only if every step passed.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$here/logs/clean-checkout}
mkdir -p "$out" && out=$(cd "$out" && pwd) || exit 1   # absolute: the script works inside the clone
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }

echo "== 0. fresh clone of HEAD $(git -C "$here" rev-parse --short HEAD)"
git clone -q "$here" "$tmp/Tether" || { echo "FAIL: git clone"; exit 1; }
cd "$tmp/Tether" || exit 1
mkdir -p logs
[ -z "$(git status --porcelain)" ]; check $? "the clone is clean ($(git ls-files | wc -l) tracked files)"

echo "== 1. licence"
grep -q 'Apache License' LICENSE && grep -q 'Version 2.0, January 2004' LICENSE; check $? "LICENSE is the Apache License 2.0"
[ -s NOTICE ]; check $? "NOTICE exists"
missing=$(git ls-files '*.c' '*.h' '*.sh' '*.py' overnight.sh | grep -vE '^(evidence|fuzz/corpus)/' | sort -u |
    while read -r f; do head -3 "$f" | grep -q 'SPDX-License-Identifier: Apache-2.0' || echo "$f"; done)
[ -z "$missing" ]; check $? "every C, header, shell and Python file has SPDX-License-Identifier: Apache-2.0${missing:+ (missing: $missing)}"
other=$(git grep -lIE 'SPDX-License-Identifier: [^A]|GNU (Lesser )?General Public License|Mozilla Public License' -- . ':!LICENSE' ':!scripts/clean_checkout.sh' ':!evidence' || true)
[ -z "$other" ]; check $? "no file names another licence${other:+ ($other)}"

echo "== 2. secrets and SDK files (whole history)"
scripts/prepush_check.sh --range HEAD > "$out/prepush.txt" 2>&1; r=$?
tail -3 "$out/prepush.txt"
[ "$r" = 0 ]; check $? "scripts/prepush_check.sh --range HEAD: no keys, SDK or licence files, ELF or big files; make verify-host passes in the clone"

echo "== 3. personal data"
mails=$(git grep -nIE '[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[a-z]{2,}' -- . ':!fuzz/corpus' |
    grep -vE 'noreply@anthropic\.com|users\.noreply\.github\.com|@example\.(com|org)' |
    grep -vE '(qnxuser|root|user)@(\$|\{|<|[0-9])' || true)
[ -z "$mails" ]; check $? "no e-mail addresses besides noreply and placeholders${mails:+: $(echo "$mails" | head -3)}"

authors=$(git log --format='%ae%n%ce' | sort -u | grep -vE 'users\.noreply\.github\.com$|^noreply@anthropic\.com$' || true)
[ -z "$authors" ]; check $? "every commit author and committer uses a noreply address${authors:+ ($authors)}"

echo "== 4. README quickstart, as written"
# The first sh block after "Then, from this repository:" runs on the host; its last line (an interactive
# ssh to node A) is replaced by running the "On node A:" block over the same ssh command.
host_block=$(awk '/^Then, from this repository:/ {f=1; next} f && /^```sh/ {b=1; next} b && /^```/ {exit} b' README.md)
a_block=$(awk '/^On node A:/ {f=1; next} f && /^```sh/ {b=1; next} b && /^```/ {exit} b' README.md)
[ -n "$host_block" ] && [ -n "$a_block" ]; check $? "README has the host block and the node A block"
printf '%s\n' "$host_block" > "$out/readme-host-block.txt"
printf '%s\n' "$a_block" > "$out/readme-node-a-block.txt"
t0=$(date +%s.%N)
ssh_line=""
while IFS= read -r line; do
    cmd=${line%%#*}; cmd=$(echo "$cmd" | sed 's/[[:space:]]*$//')
    [ -z "$cmd" ] && continue
    case "$cmd" in ssh\ *) ssh_line=$cmd; continue ;; esac
    echo "host\$ $cmd"
    bash -c "$cmd" < /dev/null > "$tmp/step.out" 2>&1; r=$?
    tail -2 "$tmp/step.out"
    [ "$r" = 0 ]; check $? "README step: $cmd"
done <<< "$host_block"
[ -n "$ssh_line" ]; check $? "the host block ends with the ssh command to node A"
while IFS= read -r line; do
    cmd=${line%%#*}; cmd=$(echo "$cmd" | sed 's/[[:space:]]*$//')
    [ -z "$cmd" ] && continue
    echo "node-a\$ $cmd"
    bash -c "$ssh_line '$cmd'" < /dev/null > "$tmp/a.out" 2>&1
    cat "$tmp/a.out"
    cat "$tmp/a.out" >> "$out/readme-node-a-output.txt"
done <<< "$a_block"
t1=$(date +%s.%N)
secs=$(awk -v a="$t0" -v b="$t1" 'BEGIN {printf "%.0f", b - a}')
echo "quickstart time from the fresh clone, README steps only (VM boot included if a VM was off; one-time setup not included): ${secs} s"
o="$out/readme-node-a-output.txt"
grep -q '^hello from node B$' "$o"; check $? "node A reads a file that exists only on B"
grep -qE '^qnxqemu-b +up ' "$o"; check $? "tether status shows B up"
grep -q 'exports of qnxqemu-b that this node may use' "$o"; check $? "tether ls lists B's exports"
grep -qE '^demo_sensor seq=[0-9]+ temp_c=' "$o"; check $? "the demo client reads B's sensor"
grep -q '^calibrate: Permission denied' "$o"; check $? "CALIBRATE is refused by B's policy, as the README says"
awk -v s="$secs" 'BEGIN {exit !(s < 900)}'; check $? "quickstart under 15 minutes (${secs} s)"

echo "== result: $fails failure(s)"
exit "$fails"
