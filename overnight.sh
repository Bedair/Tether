#!/usr/bin/env bash
# Unattended driver for Claude Code. Run it from the repository root (see KICKOFF.md). Each iteration:
#   1. preflight: disk check (stop below 10 GB), both QEMU nodes running and reachable, clocks synced
#   2. worker: a fresh Claude Code session works through docs/PLAN.md (re-reads CLAUDE.md, PROGRESS.md)
#   3. reviewer: a separate, independent Claude Code session re-runs verify-host and verify-qnx, checks every
#      PROGRESS.md claim against evidence/, writes REVIEW.md; failed claims become tasks in docs/PLAN.md
#   4. push: only if the worker succeeded and REVIEW.md says "Verdict: PASS", through the pre-push gate
#      (scripts/prepush_check.sh, installed as .git/hooks/pre-push). Never --no-verify, never force.
#
# Environment variables (all optional):
#   MAX_ITER=10 MAX_TURNS=150 ITER_TIMEOUT=3h      worker limits per iteration
#   REVIEW_TURNS=80 REVIEW_TIMEOUT=75m              reviewer limits per iteration
#   BUDGET_USD=  PERM_MODE=acceptEdits  ALLOWED_TOOLS=Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch
#   MODEL=       STALL_LIMIT=2   PUSH=1 (0 disables pushing)
# Stop early at any time with:  touch STOP     Progress: tail -f logs/overnight.log

set -u
cd "$(dirname "$0")" || exit 1
mkdir -p logs

MAX_ITER="${MAX_ITER:-10}"
MAX_TURNS="${MAX_TURNS:-150}"
REVIEW_TURNS="${REVIEW_TURNS:-80}"
BUDGET_USD="${BUDGET_USD:-}"
PERM_MODE="${PERM_MODE:-acceptEdits}"
ALLOWED_TOOLS="${ALLOWED_TOOLS:-Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch}"
MODEL="${MODEL:-}"
ITER_TIMEOUT="${ITER_TIMEOUT:-3h}"
REVIEW_TIMEOUT="${REVIEW_TIMEOUT:-75m}"
STALL_LIMIT="${STALL_LIMIT:-2}"
PUSH="${PUSH:-1}"

if ! command -v claude >/dev/null 2>&1; then
  echo "claude CLI not found in PATH" >&2
  exit 1
fi
scripts/install_hooks.sh >/dev/null

PROMPT='You are continuing the Tether project. Follow CLAUDE.md exactly.
1. Read PROGRESS.md, BLOCKERS.md, REVIEW.md (if present), docs/PLAN.md and docs/CONTEST_CHECKLIST.md. Run make doctor.
   Both QEMU nodes were just checked by scripts/nodes_up.sh (IPs in logs/ip_a and logs/ip_b; clocks synced).
2. First fix every open item in the "Review fixes" section of docs/PLAN.md. Then work through unchecked tasks
   in order (M1 to M8), test first, verifying and logging each one as CLAUDE.md requires.
   Skip Raspberry Pi tasks (QEMU only). Do not git push: overnight.sh pushes after an independent review.
3. Do not ask questions. Decide, log the decision in docs/DECISIONS.md, and continue.
4. Never claim QNX verification without evidence from a real QNX 8.0 run.
5. Before you finish this session, commit your work and rewrite MORNING_REPORT.md (commit it too).
6. Create the file DONE only when every non-human, non-Pi task in docs/PLAN.md is verified.'

REVIEW_PROMPT='You are an independent reviewer for the Tether project. You did not write this code; trust nothing.
Read CLAUDE.md, docs/PLAN.md and PROGRESS.md. Do not change source code, tests, scripts or evidence/.
You may write only REVIEW.md and the "Review fixes" section of docs/PLAN.md. Do not commit and do not push.
1. Run `make verify-host` yourself and record the exact result.
2. Run `make verify-qnx EVIDENCE_ROOT=logs/review/ITER` yourself (it must not overwrite evidence/), and record it.
   If a target does not answer, run scripts/nodes_up.sh once and retry. If a make target does not exist yet,
   record that as a finding only if PLAN.md marks the task that creates it as done.
3. For EVERY line in PROGRESS.md and every ticked [x] item in docs/PLAN.md: open the cited evidence folder and
   check that commands.txt, output.txt, the target uname -a and a date exist, that the output really shows the
   claimed result (numbers included), and that the code it names exists and builds. QNX claims need real target
   output (uname -a showing QNX 8.0.0). Labelled numbers must match the raw data.
4. Also check: no TODOs in src/, docs claims (README, LIMITATIONS, DEVPOST) backed by evidence or SOURCES.md.
5. Write REVIEW.md. Its FIRST line must be exactly "Verdict: PASS" (no failed claim, verify-host passes, and
   verify-qnx passes or is not yet due) or "Verdict: FAIL". Then: date, what you ran with results, a table of
   claims checked (claim, evidence path, OK/FAILED, reason). Under 120 lines.
6. For each FAILED claim or failing check, add an unchecked line "- [ ] [REVIEW] <what is wrong> (<evidence path>)"
   to the "## Review fixes (do first)" section near the top of docs/PLAN.md, and untick the affected PLAN item.
   Do not duplicate lines that are already there; tick a [REVIEW] line only if you verified it is now fixed.'

LOG=logs/overnight.log
say() { echo "[$(date '+%F %T')] $*" >>"$LOG"; }
say "start: MAX_ITER=$MAX_ITER MAX_TURNS=$MAX_TURNS ITER_TIMEOUT=$ITER_TIMEOUT PERM_MODE=$PERM_MODE PUSH=$PUSH"

repo_state() {
  {
    git rev-parse HEAD 2>/dev/null
    git status --porcelain 2>/dev/null
    cat PROGRESS.md 2>/dev/null
  } | md5sum | cut -d' ' -f1
}

run_claude() {   # LOGFILE TIMEOUT TURNS PROMPT
  local args=(-p "$4" --max-turns "$3" --permission-mode "$PERM_MODE"
              --allowedTools "$ALLOWED_TOOLS" --output-format text)
  [ -n "$BUDGET_USD" ] && args+=(--max-budget-usd "$BUDGET_USD")
  [ -n "$MODEL" ] && args+=(--model "$MODEL")
  timeout "$2" claude "${args[@]}" >"$1" 2>&1
}

prev_state=""
stall=0
fails=0
node_fails=0

for i in $(seq 1 "$MAX_ITER"); do
  if [ -f STOP ]; then say "STOP file found"; break; fi
  if [ -f DONE ]; then say "DONE file found"; break; fi
  n=$(printf '%02d' "$i")
  stamp=$(date +%Y%m%d-%H%M%S)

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
    sleep 300
    continue
  fi
  node_fails=0

  # 2. Worker
  iter_log="logs/iter-$n-$stamp.log"
  say "iteration $i worker -> $iter_log"
  run_claude "$iter_log" "$ITER_TIMEOUT" "$MAX_TURNS" "$PROMPT"
  rc=$?
  say "iteration $i worker exit code $rc"
  if [ "$rc" -ne 0 ]; then
    fails=$((fails + 1))
    if [ "$fails" -ge 3 ]; then say "three consecutive worker failures, stopping (see $iter_log)"; break; fi
  else
    fails=0
  fi
  state="$(repo_state)"

  # Commit anything the worker left uncommitted, so the reviewer cleanup below cannot revert it.
  git add -A && { git diff --cached --quiet || git commit -q -m "Iteration $i: uncommitted worker changes

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"; }
  review_before=$(md5sum REVIEW.md 2>/dev/null | cut -d' ' -f1)

  # 3. Independent review (separate session, fresh context)
  scripts/nodes_up.sh >>"$LOG" 2>&1 || say "nodes not reachable before review (reviewer will retry)"
  rev_log="logs/review-$n-$stamp.log"
  say "iteration $i reviewer -> $rev_log"
  run_claude "$rev_log" "$REVIEW_TIMEOUT" "$REVIEW_TURNS" "${REVIEW_PROMPT//ITER/$n}"
  say "iteration $i reviewer exit code $?"
  # The reviewer may only change REVIEW.md and docs/PLAN.md: undo anything else it touched in tracked files.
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
  git add REVIEW.md docs/PLAN.md 2>/dev/null
  git diff --cached --quiet || git commit -q -m "Review after iteration $i: ${verdict:-no verdict}

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" >>"$LOG" 2>&1

  # 4. Push through the pre-push gate
  if [ "$PUSH" = 1 ] && [ "$rc" -eq 0 ] && [ "$verdict" = "Verdict: PASS" ]; then
    if git push origin HEAD:main >>"$LOG" 2>&1; then say "iteration $i pushed $(git rev-parse --short HEAD)"
    else say "iteration $i push refused or failed (see above; pre-push gate output)"; fi
  else
    say "iteration $i not pushed (worker rc=$rc, ${verdict:-no verdict})"
  fi

  if [ "$rc" -ne 0 ]; then sleep 600; fi   # back off, for example after a usage limit
  if [ "$state" = "$prev_state" ]; then
    stall=$((stall + 1))
    if [ "$stall" -ge "$STALL_LIMIT" ]; then say "no repository change for $stall iterations, stopping"; break; fi
  else
    stall=0
  fi
  prev_state="$state"
done

say "finished. Read MORNING_REPORT.md, REVIEW.md, BLOCKERS.md and $LOG"
