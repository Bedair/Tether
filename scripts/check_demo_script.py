#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check docs/DEMO_SCRIPT.md against the demo/ scene scripts and the last passing QNX run of the scenes.

  check_demo_script.py [DOC [TRANSCRIPT]]   defaults: docs/DEMO_SCRIPT.md, evidence/M8.3/output.txt

Rules (each failure printed with a fix):
  1. The timeline rows ("| m:ss-m:ss | ...") follow each other without gaps and end before 2:55 (plan
     VIDEO.6; contest limit 3:00), and after 2:00.
  2. Every "Scene NN-name: `demo/NN-name.sh`" names an existing script and lists commands, and every
     terminal scene of the timeline (NN-name) has such a section.
  3. Every command line ("node-a$ ...", "node-b$ ...", "node-host$ ...") occurs as a line of the transcript;
     <ip-b> and <fp-b> stand for any address and fingerprint (they change between runs).
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROW = re.compile(r"^\|\s*(\d+):(\d\d)-(\d+):(\d\d)\s*\|")
SCENE = re.compile(r"^Scene (\S+): `demo/(\S+)\.sh`")
TERM = re.compile(r"^\|\s*\d+:\d\d-\d+:\d\d\s*\|\s*(\d\d-[a-z0-9-]+)\s*\|")
CMD = re.compile(r"^node-(a|b|host)\$ .*")
PLACE = {"<ip-b>": r"\d+\.\d+\.\d+\.\d+", "<fp-b>": r"sha256:[0-9a-f]+"}


def fmt(s):
    return f"{s // 60}:{s % 60:02d}"


def demo_scenes(doc):
    """Scene scripts next to the document's repository: demo/NN-name.sh."""
    d = os.path.join(ROOT, "demo")
    return {f[:-3] for f in os.listdir(d) if re.fullmatch(r"\d\d-[a-z0-9-]+\.sh", f) and f != "00-setup.sh"}


def check(doc, run):
    errs = []
    with open(doc, encoding="utf-8") as f:
        lines = f.read().splitlines()
    with open(run, encoding="utf-8", errors="replace") as f:
        ran = set(f.read().splitlines())
    end = None
    for ln in lines:
        m = ROW.match(ln)
        if not m:
            continue
        a = int(m.group(1)) * 60 + int(m.group(2))
        b = int(m.group(3)) * 60 + int(m.group(4))
        if end is not None and a != end:
            errs.append(f"timeline row starts at {fmt(a)}, the previous one ended at {fmt(end)}. fix: close the gap")
        end = b
    if end is None:
        errs.append("no timeline rows. fix: add '| m:ss-m:ss | ...' rows")
    elif end > 180 or not 120 <= end < 175:
        errs.append(f"the timeline ends at {fmt(end)}; it must end before 2:55 (contest limit 3:00). fix: retime the rows")
    scenes = demo_scenes(doc)
    listed = set()
    cur, cmds = None, 0
    def close():
        if cur is not None and cmds == 0:
            errs.append(f"scene {cur} lists no commands. fix: copy them from demo/{cur}.sh")
    for ln in lines:
        m = SCENE.match(ln)
        if m:
            close()
            cur, cmds = m.group(2), 0
            listed.add(m.group(1))
            if m.group(1) != m.group(2) or m.group(2) not in scenes:
                errs.append(f"there is no demo/{m.group(2)}.sh for scene {m.group(1)} (have {', '.join(sorted(scenes))}). fix: use a demo/ scene script")
            continue
        if CMD.match(ln):
            cmds += 1
            pat = re.escape(ln)
            for k, v in PLACE.items():
                pat = pat.replace(re.escape(k), v)
            if not any(re.fullmatch(pat, r) for r in ran):
                errs.append(f"command not in the recorded run {os.path.relpath(run, ROOT)}: {ln}. "
                            f"fix: run tests/qnx/M8.3.sh (make verify-qnx TESTS=M8.3) after changing demo/, "
                            f"and copy the command from its transcript")
    close()
    for ln in lines:
        m = TERM.match(ln)
        if m and m.group(1) not in listed:
            errs.append(f"timeline scene {m.group(1)} has no 'Scene {m.group(1)}: `demo/{m.group(1)}.sh`' section. fix: add it with its commands")
    return errs


def main():
    doc = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "DEMO_SCRIPT.md")
    run = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "evidence", "M8.3", "output.txt")
    for p in (doc, run):
        if not os.path.isfile(p):
            print(f"demo-script-check: {p} does not exist. fix: run make verify-qnx TESTS=M8.3")
            return 1
    errs = check(doc, run)
    for e in errs:
        print("demo-script-check: " + e)
    if errs:
        return 1
    print("demo-script-check: OK (every listed command is in the recorded run)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
