# Morning report (work session, 2026-11-22 late evening)

The review of iteration 1 failed only on M5.3 (unstable priority test). This session fixed it. Every
non-human, non-audit task in docs/PLAN.md is now ticked or skipped with a reason. Nothing was pushed.

## Done and verified this session
- **[REVIEW] M5.3 priority test** (qnx-verified, `evidence/M5.3/`, 4/4; `reruns.txt`, `regress-summary.txt`).
  - Cause: the two CPU hogs on B started with a random relative phase. When their 5 ms idle windows
    overlapped, the rounds without propagation gave about 19-20 ms; when they did not, about 7 ms. That is
    why a single run sometimes failed the 2x check.
  - Repeating the rounds alone did not fix it. With 3 rounds and the median, 2 of 3 runs still failed.
  - Fix: `tests/qnx/target/hog.py ... aligned` starts every busy cycle on B's monotonic clock, so both CPUs
    are idle in the same window. M5.3 now measures each loaded mode in 3 rounds and checks the median.
    The thresholds are unchanged.
  - Result: 5 of 5 runs pass. Every round without propagation was 19.2-19.5 ms, with propagation
    4.4-4.9 ms, idle 5.2-5.5 ms (QEMU, not representative).
  - Full `make verify-qnx` 22/22 tests (logs/m53full), `make verify-host` OK, `make docs-check` OK.
  - The decision and the rejected alternative (a lower margin) are in docs/DECISIONS.md. EVIDENCE_MAP
    row 25 and BENCHMARKS are updated.
  - M5.3 is ticked in M5. The `[REVIEW]` line is left for the reviewer to tick, as PLAN.md says.

## Host-verified only
- None new this session.

## Blocked / needs the human
- **M9.1 aarch64 QEMU node** (BLOCKERS.md, `evidence/M9.1/`): the needed package
  `com.qnx.qnx800.target.driver.virtio.startup` requires a myQNX login to install.
- [HUMAN] Watch the video, review the claims, upload to YouTube, make the repo public on 13 Dec, submit
  on Devpost on 14 Dec. Pick the category and check the employment contract.

## Next three tasks
1. Independent review of this fix (re-run M5.3 and `make verify-qnx`).
2. Audit sessions: AUDIT.1 (claims), AUDIT.5 (judge review), AUDIT.6 (video), AUDIT.7 (cold boot, all suites).
3. For the audit: `evidence/AUDIT.2/` was recorded with unaligned hogs.
   - Its priority-30 medians match the aligned runs.
   - Its priority-10-with-propagation median (12944 us, spread 9788-20090) depends on the hogs' phase.
     With aligned hogs it is about 19.3 ms.
   - The video caption's "low priority 12.9 ms" quotes that figure. AUDIT.1 or AUDIT.2 should decide
     whether to re-run `tests/qnx/AUDIT.2.sh` with `aligned` and update the caption, README and DEVPOST.
     I left this alone because it is in the Final audit section.

## Deadline risks
- Low. The only change this session is test code (hog.py, M5.3.sh). No product code changed.
- The AUDIT.2 low-priority figure in the video caption may need a re-run and a re-render (item 3 above).
