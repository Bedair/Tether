#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Line coverage of the portable modules (protocol, policy, TLS, link) by the host unit tests plus a
# replay of the committed fuzz corpora, measured with gcc --coverage and gcov. Host-verified only: the
# proxy and exporter (QNX resource-manager code) are covered by the QNX integration tests instead.
# Usage: scripts/coverage.sh [outdir]   (default build/coverage; prints a summary table)
set -eu
cd "$(dirname "$0")/.."
out=${1:-build/coverage}
rm -rf "$out"; mkdir -p "$out"
CFLAGS="-std=c17 -D_POSIX_C_SOURCE=200809L -O0 -g --coverage -Isrc/tetherd -Iexamples/demo-sensor -Itests/unit"
SRCS="src/tetherd/proto.c src/tetherd/policy.c src/tetherd/tls.c src/tetherd/link.c"
here=$(pwd)
# One object directory: every test and the replays add their counts to the same .gcda files.
# shellcheck disable=SC2086
for s in $SRCS; do gcc $CFLAGS -c "$s" -o "$out/$(basename "$s" .c).o"; done
objs=$(for s in $SRCS; do echo "$out/$(basename "$s" .c).o"; done)
for t in tests/unit/test_*.c; do
    n=$(basename "$t" .c)
    # shellcheck disable=SC2086
    gcc $CFLAGS -o "$out/$n" "$t" $objs -lssl -lcrypto -lpthread
    "$out/$n" >"$out/$n.log" 2>&1 || { echo "coverage: $n failed (see $out/$n.log)"; exit 1; }  # tests run from the repo root
done
for f in fuzz/fuzz_*.c; do
    n=$(basename "$f" .c)
    corpus="fuzz/corpus/${n#fuzz_}"
    [ -d "$corpus" ] || continue
    # shellcheck disable=SC2086
    gcc $CFLAGS -o "$out/${n}_replay" "$f" fuzz/replay_main.c $objs -lssl -lcrypto -lpthread
    "$out/${n}_replay" "$corpus"/* >"$out/${n}_replay.log" 2>&1 || { echo "coverage: replay $n failed"; exit 1; }
done
cd "$out"
printf '%-24s %8s %8s\n' file lines covered
for s in $SRCS; do
    b=$(basename "$s" .c)
    line=$(gcov -n -o . "$here/$s" 2>/dev/null | grep -A1 "^File '.*$b.c'" | sed -n "s/Lines executed:\([0-9.]*\)% of \([0-9]*\)/\1 \2/p")
    pct=${line% *}; tot=${line#* }
    printf '%-24s %8s %7s%%\n' "$s" "$tot" "$pct"
done
