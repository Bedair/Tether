#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M7.1 aarch64 build and wire-format layout independence.
#   1. A clean `make build ARCH=aarch64` (qcc -Vgcc_ntoaarch64le, -Wall -Wextra -Werror) builds every
#      binary; each is an AArch64 ELF for QNX (interpreter ldqnx-64.so.2). There is no aarch64 target
#      (QEMU x86_64 only, decided 2026-11-20), so the aarch64 binaries are compiled and linked, not run.
#   2. The wire-layout unit test (hand-written big-endian golden bytes for every message type, decoded
#      from every start offset 0..7) passes on the host (gcc + ASan/UBSan), and the qcc x86_64 build of
#      the same test passes on both QNX nodes with the same number of checks.
#   3. The static check that every wire byte goes through the byte-wise codec passes.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1

echo "== 1. clean aarch64 build with qcc (-Werror)"
rm -rf build/aarch64
make -s build ARCH=aarch64 > "$SCRATCH/a64.log" 2>&1
rc=$?
grep -E '^build:' "$SCRATCH/a64.log"
# Compiler diagnostics only (the echoed qcc command lines contain -Werror and are not counted).
grep -vE '^(qcc|mkdir) ' "$SCRATCH/a64.log" | grep -ciE '(warning|error):' > "$SCRATCH/a64.warn"
echo "compiler diagnostics (warning:/error:): $(cat "$SCRATCH/a64.warn")"
[ "$rc" = 0 ] && [ "$(cat "$SCRATCH/a64.warn")" = 0 ]; check $? "make build ARCH=aarch64 succeeds with -Wall -Wextra -Werror and prints no warning"
n=0; bad=0
for f in build/aarch64/bin/* build/aarch64/tests/*; do
    d=$(file -b "$f")
    printf '%s: %s\n' "${f#build/aarch64/}" "$(echo "$d" | cut -d, -f1-2,5)"
    n=$((n + 1))
    case "$d" in *"ARM aarch64"*"ldqnx-64.so.2"*) ;; *) bad=$((bad + 1)) ;; esac
done
[ "$n" -ge 7 ] && [ "$bad" = 0 ]; check $? "all $n aarch64 binaries are AArch64 ELF executables for QNX (ldqnx-64.so.2)"
for f in tether tetherd demo-sensor demo-client; do [ -x "build/aarch64/bin/$f" ] || bad=1; done
[ "$bad" = 0 ]; check $? "tether, tetherd, demo-sensor and demo-client are among them"

echo "== 2. wire-format layout test: host, then QNX x86_64 on both nodes"
make -s -f mk/host.mk build/host/test_wire_layout > /dev/null 2>&1
host_out=$(build/host/test_wire_layout 2>&1); echo "host: $host_out"
host_n=$(echo "$host_out" | sed -n 's/^test_wire_layout: \([0-9]*\) checks, 0 failed$/\1/p')
[ -n "$host_n" ]; check $? "host (gcc, ASan + UBSan): $host_n checks, 0 failed"
file -b build/x86_64/tests/test-wire-layout | cut -d, -f1-2
for node in a b; do
    out=$(t$node 'tether/tests/test-wire-layout; echo exit=$?' 2>&1); echo "node $node: $out"
    qn=$(echo "$out" | sed -n 's/^test_wire_layout: \([0-9]*\) checks, 0 failed$/\1/p')
    [ -n "$qn" ] && [ "$qn" = "$host_n" ] && echo "$out" | grep -q '^exit=0$'
    check $? "node $node (QNX 8.0, qcc x86_64): the same $host_n checks pass"
done

echo "== 3. static check: every wire byte goes through the byte-wise codec"
bash tests/host/test_wire_portable.sh > "$SCRATCH/wp" 2>&1; rc=$?
grep -E '^(PASS|FAIL)|test_wire_portable' "$SCRATCH/wp"
[ "$rc" = 0 ]; check $? "tests/host/test_wire_portable.sh passes"
finish
