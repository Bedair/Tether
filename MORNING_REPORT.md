# Morning report (audit session ending 2026-11-22 16:13)

A fresh audit session finished the final audit: AUDIT.1, .4, .5, .6 and .7 are ticked (AUDIT.2 and .3 were
done earlier). DONE is created; it counts only if the next independent review says PASS. Not pushed.

## Done and verified this session
- **AUDIT.4 remote readiness** (qnx-verified, `evidence/AUDIT.4/`). Every documented claim has a test
  (`coverage.md`). The new §7c found a real defect. B arms `TimerTimeout()` up to the deadline, and QNX's
  pipe manager answers that unblock with `EINTR`. B forwarded the `EINTR` ahead of A's `ETIMEDOUT`, and
  Python retried the read, so one read took 4009 ms. Now an `EINTR` at the deadline is reported as
  `ETIMEDOUT` (`src/tetherd/exporter.c` `job_finish()`). After the fix the read ends with `ETIMEDOUT` at
  2006 ms. Before: `before-fix-7c/` (21/22); after: `after-fix-7c/` (22/22).
- **AUDIT.1 claims** (qnx-verified, `docs/CLAIMS_AUDIT.md`, `evidence/AUDIT.1/session3/`). Cold boot (both
  VMs off), clean checkout 22/22 in 69 s, full suite 21/21, `make bench`. Corrected: 64 KiB throughput is
  now "19.1-21.7 MiB/s" (the re-run gave 19.1). The Devpost link-cut figures now cover three runs
  (479.9-606.7 ms, within 345.5 ms). Cold quickstart is now 67-69 s. The four source quotes match the
  live pages word for word.
- **AUDIT.5 judge review** (`docs/JUDGE_REVIEW.md`, `evidence/AUDIT.5/`). Scores: Tech 8, Design 8,
  Impact 6, Innovation 7, QNX-tech bonus 8, codelab 8. Three weakest points, plus what was fixed and what is
  recorded.
- **AUDIT.6 video** (`evidence/AUDIT.6/`). Nothing it shows has changed since render `cc57bc6`, so it was not
  re-rendered. ffprobe: 2:45.00, 1920x1080, 1.8 MB, committed. `BUILD_VIDEO.md` said "git-ignored";
  corrected.
- **AUDIT.7 final** (`evidence/AUDIT.7/summary.md`). Cold boot, then `make verify-host` OK,
  `make verify-qnx` OK (21 tests, 331 checks, 0 failed) and `make docs-check` OK, in one sitting
  (15:56-16:12).

## Notes for the reviewer
- The stopped audit session's leftovers were taken from `wip/2026-11-22` file by file, not merged. main at
  fb545bc failed `make verify-host`: the Devpost cited `evidence/AUDIT.1/bench/`, which existed only on
  that branch. It is restored.
- The 30-minute fuzz re-run (`evidence/AUDIT.1/fuzz/`) and the M6.2 dashboard were not repeated in this
  session. They come from the earlier audit session and M6.2.
- Guest clocks measured 1.000 of real time on both boots this session (0.90-0.94 earlier). The clock-rate
  check passed every time.

## Host-verified only
- AUDIT.5 (document) and AUDIT.6 (ffprobe).

## Blocked / needs the human
- [HUMAN] Watch `release/tether-demo.mp4`, review the claims (`docs/CLAIMS_AUDIT.md` helps), upload it to
  YouTube, make the repo public (13 Dec) and submit on Devpost (14 Dec).
- Contest checklist: pick the category and check the employment contract clauses.

## Next three tasks
1. Independent review of this session (the `EINTR` fix, the corrected ranges, DONE).
2. Human video and claims review.
3. Optional: an EVIDENCE_MAP row for the deadline `EINTR` mapping (M7.3 §7c).

## Deadline risks
- Low. Every non-human task is verified. The `EINTR` fix changes what B reports at a deadline. The full
  suite passed after it on two cold boots (`session3/suite`, `AUDIT.7/suite`).
