#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the use-case policies quoted in the docs (M9.3).

  check_usecase.py [DOC...]   default: README.md

Every ```yaml block whose preceding non-empty line names a file `config/usecase/<name>.yaml` must be exactly
that file, so the policy shown is the one `tether check-policy` validates in make verify-host
(tests/host/test_check_policy.sh checks every config/**/*.yaml). Each file in config/usecase/ must be
quoted at least once.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = re.compile(r"`(config/usecase/[\w.-]+\.yaml)`")


def check(docs):
    errs = []
    quoted = set()
    for doc in docs:
        with open(doc, encoding="utf-8") as f:
            lines = f.read().split("\n")
        last = ""
        i = 0
        while i < len(lines):
            ln = lines[i]
            if ln.strip() == "```yaml":
                j = i + 1
                while j < len(lines) and lines[j].strip() != "```":
                    j += 1
                block = "\n".join(lines[i + 1:j]) + "\n"
                m = NAME.search(last)
                if m:
                    path = os.path.join(ROOT, m.group(1))
                    quoted.add(m.group(1))
                    if not os.path.isfile(path):
                        errs.append(f"{doc}:{i + 1}: names {m.group(1)}, which does not exist. fix: add the file or the name")
                    elif open(path, encoding="utf-8").read() != block:
                        errs.append(f"{doc}:{i + 1}: the yaml block differs from {m.group(1)}. fix: copy the file into the block")
                i = j + 1
                continue
            if ln.strip():
                last = ln
            i += 1
    for f in sorted(glob.glob(os.path.join(ROOT, "config", "usecase", "*.yaml"))):
        rel = os.path.relpath(f, ROOT)
        if rel not in quoted:
            errs.append(f"{rel} is not quoted in {', '.join(docs)}. fix: show it in the use-case section")
    return errs


def main():
    docs = sys.argv[1:] or [os.path.join(ROOT, "README.md")]
    errs = check(docs)
    for e in errs:
        print(f"usecase-check: {e}")
    if errs:
        return 1
    print(f"usecase-check: OK ({len(glob.glob(os.path.join(ROOT, 'config', 'usecase', '*.yaml')))} policies quoted verbatim)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
