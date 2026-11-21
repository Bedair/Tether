#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M2.2: long libFuzzer campaign on the host. Results go to evidence/M2.2/ (log, stats, date); new corpus
# entries are merged (minimised) back into fuzz/corpus/<target> so they are committed and replayed by
# make verify-host. Usage: scripts/fuzz_campaign.sh [proto_seconds] [policy_seconds]
set -u
cd "$(dirname "$0")/.." || exit 1
P=${1:-1800}; Q=${2:-1800}
ev=evidence/M2.2; mkdir -p "$ev"
date -Is >"$ev/date.txt"
make -s -f mk/host.mk fuzz-bins || exit 1
run() { # target seconds
    local t=$1 s=$2 work=build/host/campaign-$1
    rm -rf "$work"; mkdir -p "$work"
    echo "build/host/fuzz_$t -max_total_time=$s -max_len=70000 -rss_limit_mb=2048 -print_final_stats=1 -artifact_prefix=$ev/crash-$t- $work fuzz/corpus/$t" >>"$ev/commands.txt"
    build/host/fuzz_"$t" -max_total_time="$s" -max_len=70000 -rss_limit_mb=2048 -print_final_stats=1 \
        -artifact_prefix="$ev/crash-$t-" "$work" "fuzz/corpus/$t" >"$ev/fuzz_$t.log" 2>&1
    local rc=$?
    echo "fuzz_$t exit $rc" >>"$ev/output.txt"
    grep -E '^(#[0-9]+ +DONE|stat::|Done)' "$ev/fuzz_$t.log" >>"$ev/output.txt"
    # Merge the minimised new inputs into the committed corpus.
    mkdir -p "build/host/merged-$t"
    build/host/fuzz_"$t" -merge=1 -max_len=70000 "fuzz/corpus/$t" "$work" >>"$ev/fuzz_${t}_merge.log" 2>&1
    echo "corpus fuzz/corpus/$t now $(find "fuzz/corpus/$t" -type f | wc -l) files" >>"$ev/output.txt"
    return $rc
}
: >"$ev/output.txt"; : >"$ev/commands.txt"
run proto "$P"; a=$?
run policy "$Q"; b=$?
ls "$ev"/crash-* >/dev/null 2>&1 && echo "CRASHES FOUND: $(ls "$ev"/crash-*)" >>"$ev/output.txt"
echo "campaign exit proto=$a policy=$b" >>"$ev/output.txt"
[ "$a" = 0 ] && [ "$b" = 0 ]
