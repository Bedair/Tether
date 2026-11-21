#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Check that every timed PROGRESS.md line ("YYYY-MM-DD HH:MM | ...") is consistent with git: the line's time
# must not be later than the commit that last changed it: a later time can only be typed or guessed.
# (Earlier is allowed: a line may cite an evidence time, or be committed in a batch or a correction.)
# Times are Europe/Berlin, as written by `date '+%F %H:%M'`. Uncommitted lines pass (blame gives "now").
#   scripts/check_progress_times.sh            exit 0 OK, 1 if any line fails
#   scripts/check_progress_times.sh --fix      rewrite failing times to the commit time (then commit)
set -u
cd "$(git rev-parse --show-toplevel)" || exit 1
git blame --line-porcelain PROGRESS.md | awk '/^committer-time /{t=$2} /^\t/{print t "\t" substr($0,2)}' |
python3 -I -c '
import sys, re, datetime, zoneinfo
tz = zoneinfo.ZoneInfo("Europe/Berlin")
fix = len(sys.argv) > 2 and sys.argv[2] == "--fix"
out, bad = [], 0
for raw in sys.stdin:
    t, line = raw.rstrip("\n").split("\t", 1)
    m = re.match(r"^(\d{4}-\d{2}-\d{2} \d{2}:\d{2}) \|", line)
    if m and int(t) > 0 :
        written = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M").replace(tzinfo=tz)
        commit = datetime.datetime.fromtimestamp(int(t), tz)
        late = written - commit > datetime.timedelta(minutes=1)
        if late:
            bad += 1
            why = "later than its commit"
            print("progress-times: FAIL %s is %s (%s): %s" % (m.group(1), why, commit.strftime("%Y-%m-%d %H:%M"), line[17:80]))
            if fix:
                line = commit.strftime("%Y-%m-%d %H:%M") + line[16:]
    out.append(line)
if fix and bad:
    open("PROGRESS.md", "w").write("\n".join(out) + "\n")
    print("progress-times: rewrote %d line(s) to their commit time" % bad)
elif bad:
    print("progress-times: %d line(s) fail; times must come from `date` or git, never typed" % bad)
else:
    print("progress-times: OK")
sys.exit(1 if bad and not fix else 0)
' x "${1:-}"
