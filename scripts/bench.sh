#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make bench: latency per operation (p50/p99/p99.9/max), throughput, failure-detection time, on the two
# QEMU nodes. Needs both nodes up (scripts/nodes_up.sh). Builds, deploys and starts Tether itself.
#   scripts/bench.sh [OUTDIR]   (default logs/bench; the committed run is evidence/M5.4/bench)
#   N=1000 operations per latency case, MIB=64 per throughput case, CUTS=10 link cuts.
#   PARTS="lat thru cut" (default: all) selects the parts; TETHERD_A_OPTS is passed to A's tetherd
#   (for example -R: read-ahead off, used by scripts/bench_readahead.sh for the M9.2 before/after).
# OUTDIR gets: summary.txt (one line per case), lat-<where>-<op>.txt (raw samples, microseconds),
# cut-runs.txt (raw link-cut runs), env.txt (date, uname, versions). Every number is QEMU on a laptop:
# "QEMU, not representative".
set -u
cd "$(dirname "$0")/.." || exit 1
here=$(pwd)
OUT=${1:-logs/bench}
N=${N:-1000}; MIB=${MIB:-64}; CUTS=${CUTS:-10}; PARTS=${PARTS:-lat thru cut}; TETHERD_A_OPTS=${TETHERD_A_OPTS:-}
has() { case " $PARTS " in *" $1 "*) return 0 ;; esac; return 1; }
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
make -s build >/dev/null || { echo "bench: make build failed"; exit 1; }
scripts/deploy.sh >/dev/null || { echo "bench: deploy failed. fix: run scripts/nodes_up.sh"; exit 1; }
scripts/node_setup.sh >/dev/null || { echo "bench: node setup failed"; exit 1; }
B=tether/tests/tether-bench
{
    echo "date: $(date -Is)"
    echo "node A: $(ta 'uname -a')"
    echo "node B: $(tb 'uname -a')"
    echo "tetherd: $(ta "$TETHERD -V 2>&1 | head -1")"
    echo "N=$N MIB=$MIB CUTS=$CUTS PARTS=$PARTS tetherd options on A: ${TETHERD_A_OPTS:-none}; QEMU, not representative"
} >"$OUT/env.txt"
: >"$OUT/summary.txt"
tether_start "$TETHERD_A_OPTS" >/dev/null
wait_link_up 10 || { echo "bench: the link did not come up"; exit 1; }

# shellcheck disable=SC2086
get() { scp -q $SSH_OPTS "qnxuser@$1:/tmp/$2" "$OUT/$2" && timeout 30 ssh $SSH_OPTS "qnxuser@$1" "rm -f /tmp/$2"; }
cases="open:/data/share/hello.txt read64:/dev/zero read4k:/dev/zero write64:/dev/null lseek:/data/share/hello.txt
       stat:/data/share/hello.txt readdir:/data/share devctl:/dev/demo_sensor"
fails=0
has lat || cases=""
for c in $cases; do
    op=${c%%:*}; p=${c#*:}
    r=$(ta "$B lat $op $N $NET$p /tmp/lat-remote-$op.txt"); echo "remote A->B $r" | tee -a "$OUT/summary.txt"
    echo "$r" | grep -q 'errors=0' || fails=$((fails + 1)); get "$TA_IP" "lat-remote-$op.txt"
    r=$(tb "$B lat $op $N $p /tmp/lat-local-$op.txt"); echo "local  on B $r" | tee -a "$OUT/summary.txt"
    echo "$r" | grep -q 'errors=0' || fails=$((fails + 1)); get "$TB_IP" "lat-local-$op.txt"
done
has thru && for bs in 4096 16384 65536; do
    r=$(ta "$B thru $bs $MIB $NET/data/share/big.bin"); echo "remote A->B $r" | tee -a "$OUT/summary.txt"
    echo "$r" | grep -q 'errors=0' || fails=$((fails + 1))
    r=$(tb "$B thru $bs $MIB /data/share/big.bin"); echo "local  on B $r" | tee -a "$OUT/summary.txt"
done
if has cut; then
    ta "sudo -n timeout 300 python3 tether/tests/cut.py $CUTS $NET $TB_IP 7755 3 $NET/data/share/hello.txt" >"$OUT/cut-runs.txt"
    grep '^summary' "$OUT/cut-runs.txt" | sed 's/^/link cut (silent, pf on A): /' | tee -a "$OUT/summary.txt"
    [ "$(grep -c '^run=.*result=ok' "$OUT/cut-runs.txt")" = "$CUTS" ] || fails=$((fails + 1))
fi
tether_stop
echo "bench: results in $OUT (QEMU, not representative); $fails failed case(s)"
exit "$fails"
