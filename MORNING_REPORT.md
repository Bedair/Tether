# Morning report (session ending 2026-11-22 10:50)

Both open [REVIEW] items are fixed and re-verified on QNX. Their ticks are left to the reviewer.
Not pushed: overnight.sh pushes after the independent review. DONE was not created; the final audit
section of docs/PLAN.md was not touched.

## Done and verified this session
- **[REVIEW] M8.1 codelab** (qnx-verified, 4/4 in 4 of 4 runs, `evidence/M8.1/`). The missing-file command
  now uses `2>&1` (your decision). The first re-run then hit a second flake: `2.1 s` printed for a 2000 ms
  deadline that fired about 50 ms late on QEMU. `step3_client` now prints whole tenths, cut instead of
  rounded, and the codelab explains this. The PLAN codelab task is ticked again.
- **[REVIEW] M3.2 window check on a slow device** (qnx-verified, 23/23, `evidence/M3.2/`). It now holds 40
  reads on B's `/dev/spike_slow` (5 s per read): 32 get `ETIMEDOUT` at the deadline and 8 get `EAGAIN`
  in under 500 ms (new helper `tt.py par-read`).
- **Real bug found and fixed by that check** (`src/tetherd/exporter.c`). The exporter called `close()` on
  the link I/O thread while holding the session lock. A device that blocks, like `spike_slow`, which cannot
  take unblock pulses while it sleeps, stalled that thread for seconds. Heartbeats stopped, A declared the
  link down, and B refused the reconnect (seen with `pidin` on B). A per-session closer thread now does the
  closes. A closing handle still counts toward `max_open_per_peer`, so the queue is bounded. M3.2 has a new
  check that the link stays up. THREAT_MODEL row 4, LIMITATIONS and DECISIONS are updated.
- **FIFO EBUSY as a platform observation**: `tests/qnx/fifo_ebusy.sh` (4/4, `evidence/fifo_ebusy/`),
  moved out of M5.2 §5. It runs on request only (`make verify-qnx TESTS=fifo_ebusy`). It reproduced the
  pipe manager's `EBUSY` in 5 of 5 rounds with no Tether process running. `tests/tools/fifo_busy.c` now
  bounds its waits, because one round hung with 2 openers stuck in the pipe manager. Both EBUSY entries in
  BLOCKERS.md are closed. M5.2 re-run: 24/24.

## Regression
- `make verify-host` OK. `make docs-check` OK.
- Full `make verify-qnx` (`logs/regress5/`, summary in `evidence/M3.2/regress-summary.txt`): 20 of 21
  suites passed. M8.3 failed one check, scene 6. That run uses the default EVIDENCE_ROOT, so it had just
  overwritten the committed evidence that scene 6 prints. I restored the unaffected evidence from git, and
  M8.3 then passed 12/12 (`logs/m83check`).
- Lesson: run full regressions with `EVIDENCE_ROOT=logs/...` so committed numbers stay as they are.

## Host-verified only
- Nothing new.

## Blocked / needs the human
- [HUMAN] Watch `release/tether-demo.mp4` and check the captions. Then upload to YouTube, make the repo
  public (13 Dec) and submit on Devpost (14 Dec).
- Contest checklist: pick the category, check the employment contract clauses.

## Next three tasks
1. Independent review of the two fixes (it ticks the [REVIEW] lines).
2. Final audit sessions (PLAN "Final audit"): AUDIT.1 claims audit after a cold boot, then AUDIT.2-AUDIT.7.
3. Optional: an EVIDENCE_MAP row for the closer thread (M3.2 §6).

## Deadline risks
- Low. Feature freeze is 10 Dec. The remaining work is the audit, human review, upload and submission.
- The exporter change touches handle teardown. The full suite passed with it, but the audit's cold-boot run
  is its first test from a cold start.
