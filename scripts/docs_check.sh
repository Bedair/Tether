#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make docs-check: every repository path written in backticks in the Markdown docs must exist, and every
# `make <target>` named in the docs must be a real Makefile target. M8 extends this to run the codelab.
set -u
cd "$(dirname "$0")/.." || exit 1
fail=0
targets=$(sed -n 's/^\([a-z][a-z-]*\):.*/\1/p' Makefile | sort -u)
# Planning and history documents name future files on purpose; they are not checked.
skip=" docs/PLAN.md docs/PROJECT_SPEC.md docs/CONTEST_CHECKLIST.md docs/DECISIONS.md "
for doc in README.md docs/*.md; do
    [ -f "$doc" ] || continue
    case "$skip" in *" $doc "*) continue ;; esac
    # Paths: backticked tokens that start with a top-level folder of this repository.
    while IFS= read -r p; do
        p=${p%%:*}                # drop :line suffixes
        p=${p%/}
        case "$p" in *'<'*|*'*'*|*'$'*|*'...'*) continue ;; esac   # placeholders and globs
        [ -e "$p" ] || { echo "docs-check: $doc names missing path: $p"; fail=1; }
    done < <(grep -oE '`(src|tests|fuzz|bench|examples|config|spike|docs|evidence|scripts|tools|mk|release)/[^` ]*`' "$doc" | tr -d '`' | sort -u)
    while IFS= read -r t; do
        echo "$targets" | grep -qx "$t" || { echo "docs-check: $doc names unknown target: make $t"; fail=1; }
    done < <(grep -oE '`make [a-z][a-z-]*' "$doc" | sed 's/`make //' | sort -u)
done
# README quickstart: scripts/clean_checkout.sh runs the sh block after a line starting "Then, from this
# repository:" and the one after a line starting "On node A:". A reflow that moves either anchor makes the
# clean-checkout test skip the block (found in AUDIT.1), so check the anchors here.
for anchor in 'Then, from this repository:' 'On node A:'; do
    blk=$(awk -v a="$anchor" 'index($0, a) == 1 {f=1; next} f && /^```sh/ {b=1; next} b && /^```/ {exit} b' README.md)
    [ -n "$blk" ] || { echo "docs-check: README.md has no sh block after a line starting '$anchor' (scripts/clean_checkout.sh runs it). fix: start that line with '$anchor'"; fail=1; }
done
# docs/CODELAB.md: excerpts equal the code in examples/codelab/, commands and outputs equal the last
# passing QNX run (tests/qnx/M8.1.sh), and the codelab code still builds with qcc -Werror.
if [ -f docs/CODELAB.md ]; then
    python3 -I scripts/codelab.py check || fail=1
    if [ -f "$HOME/qnx800/qnxsdp-env.sh" ]; then
        out=$(mktemp -d)
        for c in examples/codelab/*.c; do
            # shellcheck disable=SC1091
            (source "$HOME/qnx800/qnxsdp-env.sh" > /dev/null && \
                qcc -Vgcc_ntox86_64 -std=gnu17 -Wall -Wextra -Werror -o "$out/$(basename "$c" .c)" "$c") ||
                { echo "docs-check: $c does not build with qcc -Werror"; fail=1; }
        done
        rm -rf "$out"
    else
        echo "docs-check: QNX SDP not found at ~/qnx800: codelab build not checked. fix: install the SDP (make doctor)"
        fail=1
    fi
fi
# docs/EVIDENCE_MAP.md: every function, test, evidence folder and quoted output line must be real.
if [ -f docs/EVIDENCE_MAP.md ]; then
    python3 -I scripts/check_evidence_map.py || fail=1
fi
# docs/DEVPOST.md: under 600 words, every URL in docs/SOURCES.md, every measured number in its evidence.
if [ -f docs/DEVPOST.md ]; then
    python3 -I scripts/check_devpost.py || fail=1
fi
# docs/DEMO_SCRIPT.md: timeline ends before 2:55, scenes exist as demo/NN-name.sh, every command was run.
if [ -f docs/DEMO_SCRIPT.md ]; then
    python3 -I scripts/check_demo_script.py || fail=1
fi
# README.md use case (M9.3): the quoted policies are exactly config/usecase/*.yaml (checked by check-policy).
python3 -I scripts/check_usecase.py || fail=1
[ "$fail" = 0 ] && echo "docs-check: OK"
exit "$fail"
