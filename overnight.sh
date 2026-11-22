#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Unattended driver for Claude Code. Run it from the repository root (see KICKOFF.md). Each iteration:
#   1. preflight: disk check (stop below 10 GB), both QEMU nodes running and reachable, clocks synced
#   2. worker: a fresh Claude Code session works through docs/PLAN.md (re-reads CLAUDE.md, PROGRESS.md).
#      Mode per iteration: repair (while logs/REPAIR_PENDING exists), work (open non-human tasks outside the
#      "Final audit" section of docs/PLAN.md), audit (only Final audit items left: fresh auditor session).
#      Leftovers (uncommitted files) go to branch wip/<date>, never to main.
#   3. reviewer: a separate session on a cheaper model re-runs verify-host and verify-qnx, checks every
#      PROGRESS.md claim and its time against evidence/ and git, writes REVIEW.md; failures become tasks
#   4. push: only if the reviewer wrote "Verdict: PASS", through the pre-push gate
#      (scripts/prepush_check.sh, installed as .git/hooks/pre-push). Never --no-verify, never force.
#
# Usage limits are not failures: the reset time is parsed from the message and the script sleeps until then
# plus 5 minutes (30 minutes if no time is given), then retries the same step.
# A real failure is an iteration that hit no limit and added no commit to main (a crash or timeout after
# committed work is progress, not a failure).
# The run continues until DONE exists AND the same iteration's review said PASS (a DONE without a PASS is
# deleted), STOP exists, END_AT passes, or three consecutive real failures.
#
# Environment variables (all optional):
#   MAX_ITER=0 (0 = no limit)  END_AT="2026-12-14 12:00" (Europe/Berlin)
#   MAX_TURNS=150 ITER_TIMEOUT=3h MODEL=               worker (MODEL empty = the default model)
#   REVIEW_TURNS=50 REVIEW_TIMEOUT=60m REVIEW_MODEL=sonnet
#   BUDGET_USD=  PERM_MODE=acceptEdits  ALLOWED_TOOLS=Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch
#   PUSH=1 (0 disables pushing)
# Stop early at any time with:  touch STOP     Progress: tail -f logs/overnight.log

set -u
cd "$(dirname "$0")" || exit 1
mkdir -p logs

MAX_ITER="${MAX_ITER:-0}"
END_AT="${END_AT:-2026-12-14 12:00}"
MAX_TURNS="${MAX_TURNS:-150}"
ITER_TIMEOUT="${ITER_TIMEOUT:-3h}"
MODEL="${MODEL:-}"
REVIEW_TURNS="${REVIEW_TURNS:-50}"
REVIEW_TIMEOUT="${REVIEW_TIMEOUT:-60m}"
REVIEW_MODEL="${REVIEW_MODEL:-sonnet}"
BUDGET_USD="${BUDGET_USD:-}"
PERM_MODE="${PERM_MODE:-acceptEdits}"
ALLOWED_TOOLS="${ALLOWED_TOOLS:-Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch}"
PUSH="${PUSH:-1}"

if ! command -v claude >/dev/null 2>&1; then
  echo "claude CLI not found in PATH" >&2
  exit 1
fi
end_epoch=$(TZ=Europe/Berlin date -d "$END_AT" +%s) || { echo "bad END_AT: $END_AT" >&2; exit 1; }
scripts/install_hooks.sh >/dev/null

PROMPT='You are continuing the Tether project. Follow CLAUDE.md exactly.
1. Read PROGRESS.md, BLOCKERS.md, REVIEW.md (if present), docs/PLAN.md and docs/CONTEST_CHECKLIST.md. Run make doctor.
   Both QEMU nodes were just checked by scripts/nodes_up.sh (IPs in logs/ip_a and logs/ip_b; clocks synced).
2. First fix every open item in the "Review fixes" section of docs/PLAN.md. Then work through unchecked tasks
   in order (M1 to M9; M9 is the "M9 Post-audit improvements" section near the top, VIDEO tasks first),
   test first, verifying and logging each one as CLAUDE.md requires.
   Skip Raspberry Pi tasks (QEMU only). Do not git push: overnight.sh pushes after an independent review.
3. Times in PROGRESS.md, evidence and reports come only from `date` or git, never typed or estimated.
4. Commit each task when it is verified. Unfinished work left uncommitted at the end is moved to a wip/<date>
   branch by overnight.sh; earlier leftovers are on wip/* branches (reuse with git checkout wip/... -- path).
5. Do not ask questions. Decide, log the decision in docs/DECISIONS.md, and continue.
6. Never claim QNX verification without evidence from a real QNX 8.0 run.
7. Before you finish this session, commit your work and rewrite MORNING_REPORT.md (commit it too).
8. Do not work on the "Final audit (before DONE)" section of docs/PLAN.md and never create the file DONE:
   separate audit sessions do that after an independent review.'

AUDIT_PROMPT='You are an independent auditor for the Tether project, in a fresh session. You did not write this code
or its documents; trust nothing and reproduce before you believe. Follow CLAUDE.md exactly.
1. Read CLAUDE.md, docs/PLAN.md (the "Final audit (before DONE)" section), PROGRESS.md, REVIEW.md, BLOCKERS.md,
   docs/CONTEST_CHECKLIST.md. Both QEMU nodes were just checked by scripts/nodes_up.sh.
2. Work through the unchecked AUDIT items in order, as many as fit in this session. Each needs evidence in
   evidence/AUDIT.<n>/ with times from `date`. When a claim does not reproduce, correct it or remove it in every
   document where it appears (README, DEVPOST, DEMO_SCRIPT, CODELAB, captions, BENCHMARKS, EVIDENCE_MAP), and
   log the correction in docs/DECISIONS.md. You may fix tests and code when a check shows a real defect;
   never loosen a check without a measured cause.
3. Tick an AUDIT item and add its PROGRESS.md line only when its evidence shows it passed. Commit each item.
4. Only when every AUDIT item is ticked and AUDIT.7 passed in this session: create the file DONE (it counts only
   if the independent review that follows says PASS). Do not git push. Do not ask questions; log decisions.
5. Before you finish, rewrite MORNING_REPORT.md and commit.'

REPAIR_PROMPT='You are continuing the Tether project. Follow CLAUDE.md exactly. This session is REVIEW AND REPAIR ONLY:
do not start M4 or any other new task. Read PROGRESS.md, BLOCKERS.md, docs/PLAN.md, docs/DECISIONS.md (last entries).
1. Policy fuzz crash. The input is on branch wip/2026-11-20:
   git show wip/2026-11-20:evidence/M2.2/crash-policy-crash-bf9122ba897095fc4193b8166969176dbeeeef37
   Reproduce it with the gcc+sanitizer replay binary, find and fix the root cause in the policy parser, and add
   the input as a regression test: into fuzz/corpus/policy/ (replayed by make verify-host) and as a named
   unit-test case. Show the test fails before the fix and passes after.
2. Re-run the M2.2 campaign for at least 30 minutes per fuzzer: `scripts/fuzz_campaign.sh 1800 1800`
   (make it run both fuzzers if it does not). It runs longer than one tool call: start it with nohup in the
   background, logging to logs/, and wait with short calls (for example `timeout 590 tail --pid=<pid> -f /dev/null`).
   Evidence goes to a fresh evidence/M2.2/ (times from `date`). Fix every finding the same way (regression
   input + fix). Tick M2.2 in docs/PLAN.md only if the full run ends with zero crashes, and log it in PROGRESS.md.
3. Run scripts/check_progress_times.sh and make verify-host; both must pass. Confirm that nothing unfinished is
   ticked in docs/PLAN.md (M4 is not started on main; its partial work stays on wip/2026-11-20).
4. Commit, rewrite MORNING_REPORT.md, commit. Do not git push. Do not ask questions; log decisions.'

REVIEW_PROMPT='You are an independent reviewer for the Tether project. You did not write this code; trust nothing.
Read CLAUDE.md, docs/PLAN.md and PROGRESS.md. Do not change source code, tests, scripts or evidence/.
You may write only REVIEW.md and the "Review fixes" section of docs/PLAN.md. Do not commit and do not push.
Be economical: run each command once, read only the files you need.
1. Run `make verify-host` yourself and record the exact result.
2. Run `make verify-qnx EVIDENCE_ROOT=logs/review/ITER` yourself (it must not overwrite evidence/), and record it.
   If a target does not answer, run scripts/nodes_up.sh once and retry.
3. Run scripts/check_progress_times.sh: every PROGRESS.md time must come from `date` or git (no line may be
   dated later than its commit). Also spot-check evidence date.txt files against the commit that added them.
4. For EVERY line in PROGRESS.md and every ticked [x] item in docs/PLAN.md: open the cited evidence folder and
   check that commands.txt, output.txt, the target uname -a and a date exist, that the output really shows the
   claimed result (numbers included), and that the code it names exists. QNX claims need real target output
   (uname -a showing QNX 8.0.0). Labelled numbers must match the raw data. No ticked item may be unfinished.
5. Also check: no TODOs in src/, docs claims (README, LIMITATIONS, DEVPOST) backed by evidence or SOURCES.md.
6. Write REVIEW.md. Its FIRST line must be exactly "Verdict: PASS" (no failed claim, verify-host passes,
   progress times pass, verify-qnx passes) or "Verdict: FAIL". Then: date (from `date`), what you ran with
   results, a table of claims checked (claim, evidence path, OK/FAILED, reason). Under 120 lines.
7. For each FAILED claim or failing check, add an unchecked line "- [ ] [REVIEW] <what is wrong> (<evidence path>)"
   to the "## Review fixes (do first)" section near the top of docs/PLAN.md, and untick the affected PLAN item.
   Do not duplicate lines that are already there; tick a [REVIEW] line only if you verified it is now fixed.'

LOG=logs/overnight.log
say() { echo "[$(date '+%F %T')] $*" >>"$LOG"; }

# hit_limit LOGFILE: true if the session ended on a usage or rate limit.
hit_limit() {
  tail -c 4000 "$1" 2>/dev/null | grep -qiE "hit your .*limit|usage limit|out of usage credits|rate.?limit"
}

# sleep_until_reset LOGFILE: sleep until the reset time named in the limit message + 5 min, else 30 min.
sleep_until_reset() {
  local msg when zone target now secs
  msg=$(tail -c 4000 "$1" | grep -iE "limit" | tail -1)
  when=$(sed -nE 's/.*resets? (at )?([^·(]*[0-9][^·(]*).*/\2/p' <<<"$msg" | sed -E 's/[[:space:]]+$//; s/,//g')
  zone=$(sed -nE 's/.*resets? [^(]*\(([A-Za-z_]+\/[A-Za-z_]+)\).*/\1/p' <<<"$msg")
  zone=${zone:-Europe/Berlin}
  now=$(date +%s)
  target=""
  if [ -n "$when" ] && target=$(TZ="$zone" date -d "$when" +%s 2>/dev/null); then
    [ "$target" -le "$now" ] && target=$((target + 86400))   # "12:30am" already passed today -> tomorrow
    secs=$((target - now + 300))
    [ "$secs" -gt $((7 * 86400)) ] && secs=1800                  # implausible parse: fall back
    say "usage limit: '$msg' -> sleeping $((secs / 60)) min (until $(date -d "@$((now + secs))" '+%F %T'))"
  else
    secs=1800
    say "usage limit: '$msg' (no reset time parsed) -> sleeping 30 min"
  fi
  sleep "$secs"
}

run_claude() {   # LOGFILE TIMEOUT TURNS MODEL PROMPT
  local args=(-p "$5" --max-turns "$3" --permission-mode "$PERM_MODE"
              --allowedTools "$ALLOWED_TOOLS" --output-format text)
  [ -n "$BUDGET_USD" ] && args+=(--max-budget-usd "$BUDGET_USD")
  [ -n "$4" ] && args+=(--model "$4")
  timeout "$2" claude "${args[@]}" >"$1" 2>&1
}

# run_session NAME TIMEOUT TURNS MODEL PROMPT: retries after usage limits; sets SESSION_RC and SESSION_LOG.
run_session() {
  local attempt=0
  while :; do
    attempt=$((attempt + 1))
    SESSION_LOG="logs/$1-$(date +%Y%m%d-%H%M%S).log"
    say "$1 attempt $attempt -> $SESSION_LOG"
    run_claude "$SESSION_LOG" "$2" "$3" "$4" "$5"
    SESSION_RC=$?
    say "$1 exit code $SESSION_RC"
    if [ "$SESSION_RC" -ne 0 ] && hit_limit "$SESSION_LOG"; then
      save_wip "$1 stopped by a usage limit"
      sleep_until_reset "$SESSION_LOG"
      [ -f STOP ] && return
      scripts/nodes_up.sh >>"$LOG" 2>&1 || say "nodes not reachable after the limit wait"
      continue
    fi
    return
  done
}

# save_wip REASON: move uncommitted leftovers to branch wip/<date> and leave main clean.
save_wip() {
  git add -A
  if git diff --cached --quiet; then return; fi
  local br tree parent commit
  br="wip/$(date +%F)"
  tree=$(git write-tree)
  parent=(-p HEAD)
  git rev-parse -q --verify "refs/heads/$br" >/dev/null && parent+=(-p "$br")
  commit=$(printf 'Leftovers: %s\n\nNot verified. Moved off main by overnight.sh.\n\nCo-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>\n' "$1" |
           git commit-tree "$tree" "${parent[@]}")
  git update-ref "refs/heads/$br" "$commit"
  git reset -q --hard HEAD
  git clean -fdq
  say "leftovers ($1) saved to $br as $(git rev-parse --short "$commit"); main left clean"
}

# plan_open: prints "<open work tasks> <open audit items>" from docs/PLAN.md (unchecked, not [HUMAN]).
plan_open() {
  awk '/^## /{audit = ($0 ~ /^## Final audit/)}
       /^- \[ \]/ && !/\[HUMAN\]/ {if (audit) a++; else w++}
       END {print w + 0, a + 0}' docs/PLAN.md
}

last_verdict=""
say "start: MAX_ITER=$MAX_ITER END_AT='$END_AT' MAX_TURNS=$MAX_TURNS ITER_TIMEOUT=$ITER_TIMEOUT MODEL=${MODEL:-default} REVIEW_MODEL=$REVIEW_MODEL PUSH=$PUSH repair=$([ -f logs/REPAIR_PENDING ] && echo yes || echo no)"

fails=0
node_fails=0
i=0
while :; do
  if [ -f STOP ]; then say "STOP file found"; break; fi
  if [ -f DONE ]; then
    if [ "${last_verdict:-}" = "Verdict: PASS" ]; then say "DONE file found after a PASS review"; break; fi
    say "DONE file found without a PASS review in the same iteration: deleting it and continuing"
    git rm -q --cached DONE 2>/dev/null; rm -f DONE
  fi
  last_verdict=""   # DONE counts only with the review of the iteration that ends next
  if [ "$(date +%s)" -ge "$end_epoch" ]; then say "END_AT $END_AT reached"; break; fi
  if [ "$MAX_ITER" -gt 0 ] && [ "$i" -ge "$MAX_ITER" ]; then say "MAX_ITER $MAX_ITER reached"; break; fi
  i=$((i + 1))
  n=$(printf '%02d' "$i")

  # 1. Preflight
  scripts/check_disk.sh >>"$LOG" 2>&1
  if [ $? -ge 2 ]; then say "disk below minimum, stopping the run"; break; fi
  if ! scripts/nodes_up.sh >>"$LOG" 2>&1; then
    node_fails=$((node_fails + 1))
    say "QEMU nodes not reachable (attempt $node_fails)"
    if [ "$node_fails" -ge 3 ]; then
      say "nodes unreachable 3 times, stopping"
      printf '\n%s | overnight preflight | QEMU node(s) did not come up after restart, 3 attempts | see logs/overnight.log | human: check tmux sessions qnxqemu/qnxqemu-b\n' "$(date '+%F %H:%M')" >>BLOCKERS.md
      break
    fi
    i=$((i - 1)); sleep 300; continue
  fi
  node_fails=0
  save_wip "found before iteration $i"

  # 2. Worker (repair-only while logs/REPAIR_PENDING exists)
  head_before=$(git rev-parse HEAD)
  read -r open_work open_audit < <(plan_open)
  if [ -f logs/REPAIR_PENDING ]; then mode=repair; wprompt=$REPAIR_PROMPT
  elif [ "$open_work" -gt 0 ] || [ "$open_audit" -eq 0 ]; then mode=work; wprompt=$PROMPT
  else mode=audit; wprompt=$AUDIT_PROMPT; fi
  say "plan: $open_work open work task(s), $open_audit open audit item(s)"
  say "iteration $i ($mode)"
  run_session "iter-$n-$mode" "$ITER_TIMEOUT" "$MAX_TURNS" "$MODEL" "$wprompt"
  rc=$SESSION_RC
  [ -f STOP ] && { say "STOP file found"; break; }
  save_wip "worker iteration $i ended with uncommitted changes (rc=$rc)"
  progressed=0; [ "$(git rev-parse HEAD)" != "$head_before" ] && progressed=1
  if [ "$progressed" = 0 ]; then
    fails=$((fails + 1))
    say "iteration $i real failure $fails/3 (rc=$rc, new commits on main: $progressed)"
    if [ "$fails" -ge 3 ]; then say "three consecutive real failures, stopping (see $SESSION_LOG)"; break; fi
  else
    fails=0
  fi
  if [ "$progressed" = 0 ]; then
    say "iteration $i: nothing new on main, skipping review"
    sleep 600
    continue
  fi

  # 3. Independent review (separate session, cheaper model, fresh context)
  scripts/nodes_up.sh >>"$LOG" 2>&1 || say "nodes not reachable before review (reviewer will retry)"
  review_before=$(md5sum REVIEW.md 2>/dev/null | cut -d' ' -f1)
  run_session "review-$n" "$REVIEW_TIMEOUT" "$REVIEW_TURNS" "$REVIEW_MODEL" "${REVIEW_PROMPT//ITER/$n}"
  # The reviewer may only change REVIEW.md and docs/PLAN.md: undo anything else it touched.
  other=$(git diff --name-only | grep -vxE 'REVIEW.md|docs/PLAN.md' || true)
  if [ -n "$other" ]; then
    say "reviewer changed files outside its scope, reverting: $(echo "$other" | tr '\n' ' ')"
    echo "$other" | xargs -r git checkout --
  fi
  verdict=$(head -1 REVIEW.md 2>/dev/null)
  if [ "$(md5sum REVIEW.md 2>/dev/null | cut -d' ' -f1)" = "$review_before" ]; then
    verdict="stale (reviewer did not write REVIEW.md)"
  fi
  say "iteration $i review: ${verdict:-no REVIEW.md}"
  last_verdict=$verdict
  git add REVIEW.md docs/PLAN.md 2>/dev/null
  git diff --cached --quiet || git commit -q -m "Review after iteration $i: ${verdict:-no verdict}

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" >>"$LOG" 2>&1
  save_wip "files left by the reviewer in iteration $i"
  if [ "$mode" = repair ] && [ "$rc" -eq 0 ]; then
    rm -f logs/REPAIR_PENDING
    say "repair iteration done; normal work (M4 onward) from the next iteration"
  fi

  # 4. Push through the pre-push gate
  if [ "$PUSH" = 1 ] && [ "$verdict" = "Verdict: PASS" ]; then
    if git push origin HEAD:main >>"$LOG" 2>&1; then say "iteration $i pushed $(git rev-parse --short HEAD)"
    else say "iteration $i push refused or failed (see above; pre-push gate output)"; fi
  else
    say "iteration $i not pushed (${verdict:-no verdict})"
  fi

  if [ "$rc" -ne 0 ]; then sleep 600; fi   # back off after a real failure
done

say "finished. Read MORNING_REPORT.md, REVIEW.md, BLOCKERS.md and $LOG"
