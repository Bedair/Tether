#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Keep docs/CODELAB.md honest: its code is the real code and its commands were really run.

Markers in the Markdown (an HTML comment on the line right before a fenced block):
  <!-- from: examples/codelab/FILE.c -->   the block must appear verbatim (whole lines) in FILE.c
  <!-- run: host -->                       commands run on the build host, from the repository root
  <!-- run: target -->                     commands run in a shell on the QNX node (ssh -n)
  <!-- output -->                          exact output of the run block just before it

  codelab.py check [DOC] [TRANSCRIPT]
      Excerpts match their files, and every run block with its expected output matches the transcript
      of the last real run, which passed. Used by make docs-check.
  codelab.py run --target USER@HOST --ssh-opts "OPTS" [--doc DOC] [--transcript FILE]
      Runs every run block in order (host blocks get TARGET and SSH_OPTS in the environment), compares
      the output with the doc, writes the transcript (JSON) and exits 1 on any difference.
"""
import json
import os
import re
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOC = os.path.join(ROOT, "docs", "CODELAB.md")
TRANSCRIPT = os.path.join(ROOT, "evidence", "M8.1", "codelab-transcript.json")
MARK = re.compile(r"^<!-- (from: (\S+)|run: (host|target)|output) -->$")


def parse(doc):
    """Returns a list of blocks: {kind, arg, text, line}. Raises ValueError on a malformed marker."""
    lines = open(doc, encoding="utf-8").read().split("\n")
    blocks, i = [], 0
    while i < len(lines):
        m = MARK.match(lines[i])
        if not m:
            i += 1
            continue
        if i + 1 >= len(lines) or not lines[i + 1].startswith("```"):
            raise ValueError("%s:%d: marker not followed by a fenced block on the next line" % (doc, i + 1))
        j = i + 2
        while j < len(lines) and lines[j] != "```":
            j += 1
        if j >= len(lines):
            raise ValueError("%s:%d: fenced block is not closed" % (doc, i + 2))
        text = "\n".join(lines[i + 2:j])
        if m.group(2):
            kind, arg = "from", m.group(2)
        elif m.group(3):
            kind, arg = "run", m.group(3)
        else:
            kind, arg = "output", None
        blocks.append({"kind": kind, "arg": arg, "text": text, "line": i + 1})
        i = j + 1
    return blocks


def steps(blocks, doc):
    """Pairs each run block with the output block that follows it (or None: no output expected)."""
    out = []
    for k, b in enumerate(blocks):
        if b["kind"] == "output" and (k == 0 or blocks[k - 1]["kind"] != "run"):
            raise ValueError("%s:%d: output block does not follow a run block" % (doc, b["line"]))
        if b["kind"] == "run":
            nxt = blocks[k + 1] if k + 1 < len(blocks) and blocks[k + 1]["kind"] == "output" else None
            out.append({"where": b["arg"], "command": b["text"], "expected": nxt["text"] if nxt else None,
                        "line": b["line"]})
    return out


def check(doc, transcript):
    fail = 0
    try:
        blocks = parse(doc)
        st = steps(blocks, doc)
    except ValueError as e:
        print("codelab: %s" % e)
        return 1
    for b in blocks:
        if b["kind"] != "from":
            continue
        path = os.path.join(ROOT, b["arg"])
        if not os.path.isfile(path):
            print("codelab: %s:%d: names missing file %s" % (doc, b["line"], b["arg"]))
            fail = 1
            continue
        src = "\n" + open(path, encoding="utf-8").read()
        if "\n" + b["text"] + "\n" not in src:
            print("codelab: %s:%d: excerpt is not in %s verbatim (whole lines). fix: copy it again from the file"
                  % (doc, b["line"], b["arg"]))
            fail = 1
    if not os.path.isfile(transcript):
        print("codelab: no transcript %s. fix: run tests/qnx/M8.1.sh (make verify-qnx TESTS=M8.1)" % transcript)
        return 1
    rec = json.load(open(transcript, encoding="utf-8"))
    ran = rec.get("steps", [])
    if len(ran) != len(st):
        print("codelab: the doc has %d run blocks, the last run had %d. fix: make verify-qnx TESTS=M8.1"
              % (len(st), len(ran)))
        return 1
    for s, r in zip(st, ran):
        if (s["where"], s["command"], s["expected"]) != (r["where"], r["command"], r["expected"]):
            print("codelab: %s:%d: this block changed since the last QNX run. fix: make verify-qnx TESTS=M8.1"
                  % (doc, s["line"]))
            fail = 1
        elif not r["ok"]:
            print("codelab: %s:%d: the last QNX run gave a different output or exit status" % (doc, s["line"]))
            fail = 1
    if not fail:
        print("codelab: OK (%d excerpts match their files; %d run blocks match the passing run of %s)"
              % (sum(b["kind"] == "from" for b in blocks), len(st), rec.get("date", "?")))
    return fail


def run(doc, transcript, target, ssh_opts):
    st = steps(parse(doc), doc)
    env = dict(os.environ, TARGET=target, SSH_OPTS=ssh_opts)
    results, fail = [], 0
    for s in st:
        if s["where"] == "host":
            argv = ["bash", "-c", "set -e\n" + s["command"]]
        else:
            argv = ["ssh", "-n"] + shlex.split(ssh_opts) + [target, s["command"]]
        try:
            p = subprocess.run(argv, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               timeout=120)
            actual, rc = p.stdout.decode("utf-8", "replace").rstrip("\n"), p.returncode
        except subprocess.TimeoutExpired:
            actual, rc = "(timed out after 120 s)", -1
        ok = rc == 0 and (s["expected"] is None or actual == s["expected"])
        print("== %s (doc line %d): %s" % (s["where"], s["line"], "ok" if ok else "MISMATCH (exit %d)" % rc))
        print("$ " + s["command"].replace("\n", "\n$ "))
        print(actual)
        if not ok and s["expected"] is not None:
            print("-- expected:\n" + s["expected"])
        fail |= not ok
        results.append({"where": s["where"], "command": s["command"], "expected": s["expected"],
                        "actual": actual, "exit": rc, "ok": ok})
    date = subprocess.run(["date", "-Is"], stdout=subprocess.PIPE).stdout.decode().strip()
    os.makedirs(os.path.dirname(transcript), exist_ok=True)
    with open(transcript, "w", encoding="utf-8") as f:
        json.dump({"date": date, "target": target.split("@")[-1], "steps": results}, f, indent=1)
        f.write("\n")
    print("codelab: %d of %d run blocks ok" % (sum(r["ok"] for r in results), len(results)))
    return 1 if fail else 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "check":
        return check(argv[2] if len(argv) > 2 else DOC, argv[3] if len(argv) > 3 else TRANSCRIPT)
    if len(argv) >= 2 and argv[1] == "run":
        opts = {"--doc": DOC, "--transcript": TRANSCRIPT, "--target": None, "--ssh-opts": ""}
        a = argv[2:]
        while a:
            if a[0] not in opts or len(a) < 2:
                break
            opts[a[0]] = a[1]
            a = a[2:]
        if a or not opts["--target"]:
            print(__doc__)
            return 2
        return run(opts["--doc"], opts["--transcript"], opts["--target"], opts["--ssh-opts"])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
