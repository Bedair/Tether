#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check docs/EVIDENCE_MAP.md against the repository (run with python3 -I).

Every table row between the markers <!-- map:begin --> and <!-- map:end --> has six cells:
  | # | QNX feature | Code | Test | Evidence | Excerpt |
and is checked like this:
  Code      backticked C files, each followed by backticked `name()` tokens: the file exists and
            defines each named function (a line starting in column 0 that contains `name(` and does
            not end with ';').
  Test      backticked test scripts (an optional section mark after them is ignored): each exists.
  Evidence  one backticked evidence folder: it has output.txt, commands.txt, date.txt and a target
            uname file that says QNX 8.0.0; a tests/qnx/<id>.sh in the Test cell must match the folder
            name <id>, so the evidence really comes from that test.
  Excerpt   one backticked string: it occurs verbatim in the folder's output.txt. If the Test cell
            names a section (for example "§3" or "§2-3"), the excerpt must lie inside the section of
            output.txt headed "== 3." (or "== 2-3.", or a range such as "== 2-3." containing 3).
Exit 0 and print "evidence-map: OK (N rows)" when every row passes; otherwise print one line per
problem, saying what is wrong and how to fix it, and exit 1.
Usage: scripts/check_evidence_map.py [map-file]   (default docs/EVIDENCE_MAP.md; paths are relative to
the repository root, which is the parent of this script's folder).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TICK = re.compile(r"`([^`]+)`")


def defines(path, name):
    pat = re.compile(r"^[A-Za-z_].*\b" + re.escape(name) + r"\(")
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if pat.match(line) and not line.rstrip().endswith(";"):
                return True
    return False


def section_text(output, mark):
    """Text of the output.txt section that matches a section mark such as '3' or '2-3', or None."""
    parts = re.split(r"^== ", output, flags=re.M)
    for part in parts[1:]:
        m = re.match(r"(\d+)(?:-(\d+))?\.", part)
        if not m:
            continue
        label = m.group(0)[:-1]
        lo = int(m.group(1))
        hi = int(m.group(2) or lo)
        if label == mark or (mark.isdigit() and lo <= int(mark) <= hi):
            return part
    return None


def check_row(n, cells, problems):
    def bad(msg):
        problems.append("evidence-map: row %s: %s" % (n, msg))

    feature, code, test, evid, excerpt = cells[1:6]
    if not feature.strip():
        bad("the feature cell is empty. fix: name the QNX feature")

    # Code: files and the functions that follow each of them.
    cur = None
    nfuncs = 0
    for tok in TICK.findall(code):
        if tok.endswith("()"):
            if cur is None:
                bad("function %s is not preceded by a file. fix: write `file.c` `%s` " % (tok, tok))
                continue
            nfuncs += 1
            if os.path.isfile(cur) and not defines(cur, tok[:-2]):
                bad("%s does not define %s. fix: correct the function name or the file" % (cur, tok))
        else:
            cur = os.path.join(ROOT, tok)
            if not os.path.isfile(cur):
                bad("code file %s does not exist. fix: correct the path" % tok)
    if nfuncs == 0:
        bad("no function named in the code cell. fix: add `file.c` `function()`")

    # Test scripts.
    tests = [t for t in TICK.findall(test) if t.startswith("tests/")]
    if not tests:
        bad("no test script in the test cell. fix: name the tests/... script that proves the row")
    for t in tests:
        if not os.path.isfile(os.path.join(ROOT, t)):
            bad("test %s does not exist. fix: correct the path" % t)

    # Evidence folder.
    ev = [e.rstrip("/") for e in TICK.findall(evid)]
    if len(ev) != 1 or not ev[0].startswith("evidence/"):
        bad("the evidence cell must hold exactly one `evidence/<id>/` folder")
        return
    d = os.path.join(ROOT, ev[0])
    if not os.path.isdir(d):
        bad("evidence folder %s does not exist. fix: run the test with make verify-qnx" % ev[0])
        return
    for need in ("output.txt", "commands.txt", "date.txt"):
        if not os.path.isfile(os.path.join(d, need)):
            bad("%s has no %s. fix: re-run the test with make verify-qnx" % (ev[0], need))
    unames = [u for u in os.listdir(d) if u.startswith("uname-target")]
    qnx = False
    for u in unames:
        with open(os.path.join(d, u), encoding="utf-8", errors="replace") as f:
            txt = f.read()
        if "QNX" in txt and "8.0.0" in txt:
            qnx = True
    if not qnx:
        bad("%s has no uname-target file showing QNX 8.0.0. fix: map only QNX-verified evidence" % ev[0])
    eid = os.path.basename(ev[0])
    for t in tests:
        m = re.match(r"tests/qnx/(.+)\.sh$", t)
        if m and m.group(1) != eid:
            bad("test %s writes evidence/%s/, not %s. fix: pair the test with its own folder"
                % (t, m.group(1), ev[0]))

    # Excerpt.
    ex = TICK.findall(excerpt)
    if len(ex) != 1:
        bad("the excerpt cell must hold exactly one backticked string copied from output.txt")
        return
    out = os.path.join(d, "output.txt")
    if os.path.isfile(out):
        with open(out, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if ex[0] not in text:
            bad("excerpt not found in %s/output.txt: %r. fix: copy the line exactly" % (ev[0], ex[0]))
            return
        for mark in re.findall(r"§(\d+(?:-\d+)?)", test):
            sec = section_text(text, mark)
            if sec is None:
                bad("%s/output.txt has no section '== %s.'. fix: correct the section mark" % (ev[0], mark))
            elif ex[0] not in sec:
                bad("the excerpt is in %s/output.txt but not in section %s. fix: correct the section mark"
                    % (ev[0], mark))


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "EVIDENCE_MAP.md")
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        print("evidence-map: cannot read %s: %s" % (path, e.strerror))
        return 1
    problems = []
    inside = False
    rows = 0
    seen = set()
    for line in lines:
        s = line.strip()
        if s == "<!-- map:begin -->":
            inside = True
            continue
        if s == "<!-- map:end -->":
            inside = False
            continue
        if not inside or not s.startswith("|"):
            continue
        cells = [c.strip() for c in s.strip("|").split("|")]
        if cells[0] in ("#", "") or set(cells[0]) <= set("-: "):
            continue  # header and separator
        if len(cells) != 6:
            problems.append("evidence-map: row %s has %d cells, expected 6 (# | feature | code | test | "
                            "evidence | excerpt); a '|' inside a cell is not allowed" % (cells[0], len(cells)))
            continue
        if cells[0] in seen:
            problems.append("evidence-map: row number %s is used twice" % cells[0])
        seen.add(cells[0])
        rows += 1
        check_row(cells[0], cells, problems)
    if rows == 0:
        problems.append("evidence-map: no rows between <!-- map:begin --> and <!-- map:end --> in %s" % path)
    for p in problems:
        print(p)
    if problems:
        return 1
    print("evidence-map: OK (%d rows)" % rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
