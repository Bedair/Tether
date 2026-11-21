#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M5.4 make bench: one full run (N=1000 per latency case, 64 MiB per throughput case, 10 link cuts)
# into this evidence folder (bench/), then sanity checks on the results. QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
cd "$here" || exit 1
fails=0
check() { if [ "$1" = 0 ]; then echo "PASS: $2"; else echo "FAIL: $2"; fails=$((fails + 1)); fi; }
make bench BENCH_OUT="$SCRATCH/bench"; rc=$?
check "$rc" "make bench completed with 0 failed cases"
S="$SCRATCH/bench/summary.txt"
[ "$(grep -c '^remote A->B lat .* errors=0' "$S")" = 8 ] && [ "$(grep -c '^local  on B lat .* errors=0' "$S")" = 8 ]
check $? "8 operations measured over /net and locally, no errors"
bad=0; for f in "$SCRATCH"/bench/lat-*.txt; do [ "$(grep -c . "$f")" = 1000 ] || bad=$((bad + 1)); done
[ "$bad" = 0 ] && [ "$(find "$SCRATCH/bench" -name 'lat-*.txt' | wc -l)" = 16 ]; check $? "16 raw sample files with 1000 samples each"
[ "$(grep -c '^remote A->B thru .* errors=0' "$S")" = 3 ]; check $? "throughput at 4, 16 and 64 KiB reads"
[ "$(grep -c '^run=.*result=ok' "$SCRATCH/bench/cut-runs.txt")" = 10 ]; check $? "10 link cuts with detection and recovery times"
echo "== result: $fails failure(s)"
exit "$fails"
