#!/bin/bash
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
# docs/EVIDENCE_MAP.md: every function, test, evidence folder and quoted output line must be real.
if [ -f docs/EVIDENCE_MAP.md ]; then
    python3 -I scripts/check_evidence_map.py || fail=1
fi
[ "$fail" = 0 ] && echo "docs-check: OK"
exit "$fail"
