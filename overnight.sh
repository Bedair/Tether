#!/usr/bin/env bash
# Unattended driver for Claude Code. Run it from the repository root, inside a disposable VM or a
# dedicated user account (see KICKOFF.md). Each iteration is a fresh Claude Code session that re-reads
# CLAUDE.md, PROGRESS.md and docs/PLAN.md, so progress survives context limits and crashes.
#
# Environment variables (all optional):
#   MAX_ITER=10         maximum iterations
#   MAX_TURNS=150       agentic turns per iteration (print mode)
#   BUDGET_USD=         spend cap per iteration (print mode); leave empty for no cap
#   PERM_MODE=acceptEdits
#   ALLOWED_TOOLS=Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch
#   MODEL=              optional model name or alias
#   ITER_TIMEOUT=3h     wall-clock limit per iteration
#   STALL_LIMIT=2       stop after this many iterations without any repository change
# Stop early at any time with:  touch STOP

set -u
cd "$(dirname "$0")" || exit 1
mkdir -p logs

MAX_ITER="${MAX_ITER:-10}"
MAX_TURNS="${MAX_TURNS:-150}"
BUDGET_USD="${BUDGET_USD:-}"
PERM_MODE="${PERM_MODE:-acceptEdits}"
ALLOWED_TOOLS="${ALLOWED_TOOLS:-Read,Write,Edit,Glob,Grep,Bash,WebFetch,WebSearch}"
MODEL="${MODEL:-}"
ITER_TIMEOUT="${ITER_TIMEOUT:-3h}"
STALL_LIMIT="${STALL_LIMIT:-2}"

if ! command -v claude >/dev/null 2>&1; then
  echo "claude CLI not found in PATH" >&2
  exit 1
fi

PROMPT='You are continuing the Tether project. Follow CLAUDE.md exactly.
1. Read PROGRESS.md, BLOCKERS.md, docs/PLAN.md and docs/CONTEST_CHECKLIST.md. Run make doctor.
2. Work through unchecked tasks in order, test first, verifying and logging each one as CLAUDE.md requires.
3. Do not ask questions. Decide, log the decision in docs/DECISIONS.md, and continue.
4. Never claim QNX verification without evidence from a real QNX 8.0 run.
5. Before you finish this session, rewrite MORNING_REPORT.md and commit your work.
6. Create the file DONE only when every non-human task in docs/PLAN.md is verified.'

LOG=logs/overnight.log
echo "[$(date '+%F %T')] start: MAX_ITER=$MAX_ITER MAX_TURNS=$MAX_TURNS PERM_MODE=$PERM_MODE" >>"$LOG"

repo_state() {
  {
    git rev-parse HEAD 2>/dev/null
    git status --porcelain 2>/dev/null
    cat PROGRESS.md 2>/dev/null
  } | md5sum | cut -d' ' -f1
}

prev_state=""
stall=0
fails=0

for i in $(seq 1 "$MAX_ITER"); do
  if [ -f STOP ]; then echo "[$(date '+%F %T')] STOP file found" >>"$LOG"; break; fi
  if [ -f DONE ]; then echo "[$(date '+%F %T')] DONE file found" >>"$LOG"; break; fi

  iter_log="logs/iter-$(printf '%02d' "$i")-$(date +%Y%m%d-%H%M%S).log"
  echo "[$(date '+%F %T')] iteration $i -> $iter_log" >>"$LOG"

  args=(-p "$PROMPT" --max-turns "$MAX_TURNS" --permission-mode "$PERM_MODE"
        --allowedTools "$ALLOWED_TOOLS" --output-format text)
  [ -n "$BUDGET_USD" ] && args+=(--max-budget-usd "$BUDGET_USD")
  [ -n "$MODEL" ] && args+=(--model "$MODEL")

  if command -v timeout >/dev/null 2>&1; then
    timeout "$ITER_TIMEOUT" claude "${args[@]}" >"$iter_log" 2>&1
  else
    claude "${args[@]}" >"$iter_log" 2>&1
  fi
  rc=$?
  echo "[$(date '+%F %T')] iteration $i exit code $rc" >>"$LOG"

  if [ "$rc" -ne 0 ]; then
    fails=$((fails + 1))
    if [ "$fails" -ge 3 ]; then
      echo "[$(date '+%F %T')] three consecutive failures, stopping (see $iter_log)" >>"$LOG"
      break
    fi
    sleep 600   # back off, for example after a usage limit
  else
    fails=0
  fi

  state="$(repo_state)"
  if [ "$state" = "$prev_state" ]; then
    stall=$((stall + 1))
    if [ "$stall" -ge "$STALL_LIMIT" ]; then
      echo "[$(date '+%F %T')] no repository change for $stall iterations, stopping" >>"$LOG"
      break
    fi
  else
    stall=0
  fi
  prev_state="$state"
done

echo "[$(date '+%F %T')] finished. Read MORNING_REPORT.md, BLOCKERS.md and $LOG" >>"$LOG"
