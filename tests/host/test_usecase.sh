#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host test of scripts/check_usecase.py: the README quotes the use-case policies verbatim; a changed
# block, a missing file and an unquoted policy are caught.
set -u
cd "$(dirname "$0")/../.." || exit 1
pass=0; fail=0
ok() { echo "PASS: $1"; pass=$((pass + 1)); }
no() { echo "FAIL: $1"; fail=$((fail + 1)); }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
python3 -I scripts/check_usecase.py > "$tmp/o" 2>&1 && ok "README quotes the use-case policies ($(cat "$tmp/o"))" || no "README: $(cat "$tmp/o")"
sed 's/timeout_ms: 200$/timeout_ms: 300/' README.md > "$tmp/r1.md"
python3 -I scripts/check_usecase.py "$tmp/r1.md" > "$tmp/o" 2>&1; grep -q 'differs from config/usecase/sensor-board.yaml' "$tmp/o" && ok "a changed value in a quoted policy is caught" || no "changed value: $(cat "$tmp/o")"
sed 's|`config/usecase/compute-board.yaml`|`config/usecase/missing.yaml`|' README.md > "$tmp/r2.md"
python3 -I scripts/check_usecase.py "$tmp/r2.md" > "$tmp/o" 2>&1
grep -q 'names config/usecase/missing.yaml, which does not exist' "$tmp/o" && grep -q 'compute-board.yaml is not quoted' "$tmp/o"
[ $? = 0 ] && ok "a missing file and an unquoted policy are caught" || no "missing: $(cat "$tmp/o")"
for f in config/usecase/*.yaml; do
    make -s -f mk/host.mk build/host/tether >/dev/null || exit 1
    build/host/tether check-policy "$f" > /dev/null 2>&1 && ok "tether check-policy $f" || no "check-policy $f"
done
echo "usecase-check: $pass passed, $fail failed"
[ "$fail" = 0 ]
