#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make verify-host: everything that can be checked on the WSL host. Required by the pre-push gate.
#   0. PROGRESS.md line times are not later than their commits (scripts/check_progress_times.sh)
#   1. lint: shellcheck (warnings and errors) on scripts/, tests/, demo/, overnight.sh; no TODO/FIXME markers
#      in src/, tests/, fuzz/, examples/, scripts/; portable C builds with -Wall -Wextra -Werror -Wpedantic
#   2. unit tests (gcc + AddressSanitizer + UBSan)
#   3. host script tests (tests/host/test_*.sh)
#   4. fuzz smoke: every fuzz/fuzz_*.c runs FUZZ_SECONDS (default 20) with libFuzzer when clang is
#      available, and its committed corpus is replayed with gcc + sanitizers in any case
# The M0 spike (spike/) is kept for the record and is not linted.
set -u
cd "$(dirname "$0")/.." || exit 1
FUZZ_SECONDS=${FUZZ_SECONDS:-20}
CLANG=${CLANG:-$HOME/.local/llvm20/bin/clang}
mkdir -p build/host logs
fail=0
step() { echo "verify-host: == $*"; }
bad() { echo "verify-host: FAIL $*"; fail=1; }

step "lint: shellcheck"
SC=$(command -v shellcheck || echo "$HOME/.local/bin/shellcheck")
if [ ! -x "$SC" ]; then
    bad "shellcheck not found. fix: pip install --user --break-system-packages shellcheck-py"
else
    mapfile -t shfiles < <(find scripts tests demo -name '*.sh' -type f | sort; find demo/node -type f | sort; echo overnight.sh)
    if "$SC" -S warning -x "${shfiles[@]}"; then echo "verify-host: shellcheck OK (${#shfiles[@]} files)"; else bad "shellcheck"; fi
fi

step "lint: no TODO/FIXME markers"
if grep -rnE '\b(TODO|FIXME|XXX)\b' src tests fuzz examples scripts 2>/dev/null \
        --exclude=verify_host.sh; then
    bad "TODO/FIXME markers found (definition of done: no TODOs)"
else
    echo "verify-host: no markers"
fi

step "PROGRESS.md times match git (never typed)"
if ! scripts/check_progress_times.sh; then bad "PROGRESS.md times (fix: scripts/check_progress_times.sh --fix, then commit)"; fi

step "unit tests"
if ! make -s -f mk/host.mk unit; then bad "unit tests"; fi

step "host script tests"
n=0
for t in tests/host/test_*.sh; do
    [ -e "$t" ] || continue
    n=$((n + 1))
    if bash "$t"; then echo "verify-host: $t OK"; else bad "$t"; fi
done
echo "verify-host: $n host script test(s) run"

step "fuzz smoke"
fuzzers=$(make -s -f mk/host.mk print-fuzzers)
if [ -z "$fuzzers" ]; then
    echo "verify-host: no fuzz targets yet"
else
    if ! make -s -f mk/host.mk replay-bins; then bad "building the corpus replay drivers"; fi
    for f in $fuzzers; do
        name=${f#fuzz_}
        corpus=fuzz/corpus/$name
        if [ ! -d "$corpus" ] || [ -z "$(ls -A "$corpus")" ]; then bad "$f has no committed corpus in $corpus"; continue; fi
        if "build/host/${f}_replay" "$corpus"; then
            echo "verify-host: $f corpus replay OK"
        else
            bad "$f corpus replay"
        fi
    done
    if [ -x "$CLANG" ]; then
        if make -s -f mk/host.mk fuzz-bins CLANG="$CLANG"; then
            for f in $fuzzers; do
                name=${f#fuzz_}
                work=build/host/corpus-$name
                rm -rf "$work"; mkdir -p "$work"
                if "build/host/$f" -max_total_time="$FUZZ_SECONDS" -max_len=70000 -rss_limit_mb=1024 \
                        -artifact_prefix=build/host/ "$work" "fuzz/corpus/$name" >"logs/fuzz_smoke_$name.log" 2>&1; then
                    echo "verify-host: $f ${FUZZ_SECONDS}s libFuzzer OK ($(grep -o 'Done [0-9]* runs' "logs/fuzz_smoke_$name.log"))"
                else
                    bad "$f found a crash (see logs/fuzz_smoke_$name.log and build/host/crash-*)"
                fi
            done
        else
            bad "building the libFuzzer targets with $CLANG"
        fi
    else
        echo "verify-host: clang not found at $CLANG: corpus replay only (make doctor shows the fix)"
    fi
fi

if [ "$fail" = 0 ]; then echo "verify-host: OK"; else echo "verify-host: FAILED"; fi
exit "$fail"
