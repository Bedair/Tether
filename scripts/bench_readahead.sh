#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M9.2 before/after: the make bench latency and throughput parts (scripts/bench.sh, PARTS="lat thru"), run
# RUNS times with read-ahead on and RUNS times with it off (A's tetherd -R), alternated in the order
# P N N P P N N P ... (P = read-ahead on, N = off), same build, same nodes, same files.
#   scripts/bench_readahead.sh [OUTDIR]   (default logs/bench-ra; the committed run is evidence/M9.2/bench)
# OUTDIR gets one folder per run (runK-P, runK-N: the full bench.sh output) and stats.txt: per mode, the
# median and the min-max over the runs of each throughput case (MiB/s) and of each remote latency p50 (us).
# QEMU, not representative.
set -u
cd "$(dirname "$0")/.." || exit 1
OUT=${1:-logs/bench-ra}
RUNS=${RUNS:-5}
mkdir -p "$OUT"
order=()
for ((k = 0; k < 2 * RUNS; k++)); do
    case $((k % 4)) in 0 | 3) order+=(P) ;; *) order+=(N) ;; esac
done
fails=0
for ((k = 0; k < 2 * RUNS; k++)); do
    m=${order[$k]}; d="$OUT/run$((k + 1))-$m"
    opts=""; [ "$m" = N ] && opts="-R"
    echo "-- run $((k + 1)) mode $m ($(date '+%F %H:%M:%S'))"
    PARTS="lat thru" TETHERD_A_OPTS="$opts" scripts/bench.sh "$d" | grep -E '^remote A->B (thru|lat op=(read64|read4k|lseek|open) )|^bench:'
    [ "${PIPESTATUS[0]}" = 0 ] || fails=$((fails + 1))
done
python3 -I - "$OUT" > "$OUT/stats.txt" <<'EOF'
import glob, os, re, statistics, sys
out = sys.argv[1]
rows = {}
for d in sorted(glob.glob(os.path.join(out, "run*-[PN]"))):
    mode = d[-1]
    for ln in open(os.path.join(d, "summary.txt")):
        m = re.match(r"remote A->B thru bs=(\d+) .* mib_per_s=([\d.]+)", ln)
        if m:
            rows.setdefault((f"thru bs={m.group(1)} MiB/s", mode), []).append(float(m.group(2)))
        m = re.match(r"remote A->B lat op=(\w+) .* p50=(\d+)", ln)
        if m:
            rows.setdefault((f"lat {m.group(1)} p50 us", mode), []).append(float(m.group(2)))
names = sorted({k[0] for k in rows}, key=lambda s: (not s.startswith("thru"), s))
label = {"P": "read-ahead on ", "N": "read-ahead off"}
print("M9.2 read-ahead before/after; median and min-max over the runs; QEMU, not representative")
for n in names:
    for mode in "NP":
        v = rows.get((n, mode), [])
        if v:
            print(f"{n:<22} {label[mode]} runs={len(v)} median={statistics.median(v):.1f} "
                  f"min={min(v):.1f} max={max(v):.1f} values={','.join(f'{x:g}' for x in v)}")
EOF
cat "$OUT/stats.txt"
echo "bench-readahead: $fails failed run(s); results in $OUT"
exit "$fails"
