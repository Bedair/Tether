#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check docs/DEVPOST.md (or the file given) against the repository.

Rules, each one printed with a fix when it fails:
  1. Under 600 words (Markdown syntax and URLs not counted as words).
  2. Every http(s) URL is listed in docs/SOURCES.md (CLAUDE.md: every claim needs a source).
  3. Every measured number (a number followed by ms, us, s, MiB/s, KiB, MiB or %) sits in a paragraph that
     names at least one evidence file in backticks (`evidence/...`), the file exists, and the number occurs
     as a whole token in one of the paragraph's evidence files. Measured numbers only (CLAUDE.md rule 2).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIMIT = 600
URL = re.compile(r"https?://[^\s)>\]]+")
EVID = re.compile(r"`(evidence/[^`\s]+)`")
# A measured number: digits with an optional decimal part (and an optional range "a-b"), then a unit.
MEASURED = re.compile(r"(?<![\w.])(\d+(?:\.\d+)?)(?:-(\d+(?:\.\d+)?))? ?(ms|us|MiB/s|KiB|MiB|s|%)(?![\w/])")


def words(text):
    text = re.sub(r"<!--.*?-->", " ", text, flags=re.S)
    text = URL.sub(" ", text)
    text = re.sub(r"[#*`|>\[\]()_-]+", " ", text)
    return len(text.split())


def check(path):
    errs = []
    with open(path, encoding="utf-8") as f:
        text = f.read()
    n = words(text)
    if n >= LIMIT:
        errs.append(f"{path}: {n} words, over the {LIMIT}-word limit. fix: shorten the text")
    with open(os.path.join(ROOT, "docs", "SOURCES.md"), encoding="utf-8") as f:
        sources = f.read()
    for u in sorted(set(URL.findall(text))):
        u = u.rstrip(".,;:")
        if u not in sources:
            errs.append(f"{path}: URL not listed in docs/SOURCES.md: {u}. fix: add it there with what it supports")
    for para in re.split(r"\n\s*\n", text):
        nums = []
        for m in MEASURED.finditer(para):
            for v in (m.group(1), m.group(2)):
                if v is not None:
                    nums.append((v, m.group(3)))
        if not nums:
            continue
        files = EVID.findall(para)
        first = para.strip().splitlines()[0][:60]
        if not files:
            errs.append(f"{path}: paragraph '{first}...' has measured numbers but names no evidence file. "
                        f"fix: add the `evidence/...` file the numbers come from")
            continue
        contents = []
        for e in files:
            p = os.path.join(ROOT, e)
            if not os.path.isfile(p):
                errs.append(f"{path}: evidence file {e} does not exist. fix: name the file that holds the number")
                continue
            with open(p, encoding="utf-8", errors="replace") as f:
                contents.append(f.read())
        if len(contents) != len(files):
            continue
        for v, unit in nums:
            tok = re.compile(r"(?<![\d.])" + re.escape(v) + r"(?![\d])")
            if not any(tok.search(c) for c in contents):
                errs.append(f"{path}: '{v} {unit}' does not occur in {', '.join(files)}. "
                            f"fix: quote the measured value from the evidence")
    return n, errs


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "DEVPOST.md")
    if not os.path.isfile(path):
        print(f"devpost-check: {path} does not exist. fix: write it (docs/PLAN.md, M8)")
        return 1
    n, errs = check(path)
    for e in errs:
        print("devpost-check: " + e)
    if errs:
        return 1
    print(f"devpost-check: OK ({n} words)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
