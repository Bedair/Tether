Verdict: FAIL

Date: 2026-11-22 22:27 (from `date`). Reviewed commit: 0b7238b (working tree clean at start).

## What I ran

| Command | Result |
|---|---|
| `make verify-host` | exit 0, "verify-host: OK" (11 host script tests, corpus replay 661 policy + 264 proto inputs, 20 s libFuzzer each, no crash) |
| `scripts/check_progress_times.sh` | "progress-times: OK" |
| `make verify-qnx EVIDENCE_ROOT=logs/review/01` (first try) | killed by the 10 min background limit after 17 tests, all 0 failed; discarded and re-run |
| `make verify-qnx EVIDENCE_ROOT=logs/review/01` (full re-run) | **exit 2**. 21 of 22 tests 0 failed (M7.1 14/14, M9.2 22/22, ...). **M5.3: 3 passed, 1 failed**. evidence/ untouched. Target `uname -a`: `QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64` |
| `grep TODO\|FIXME src/` | no matches |

M5.3 failure (logs/review/01/M5.3/output.txt:30): "before: without propagation the priority-30 client is delayed like the others (p50 7161 vs 4701 us after)". The test needs the no-propagation p30 p50 to exceed 2x the with-propagation one. The same test passed in the first (killed) run, and the committed AUDIT.2 data gave 14.6-20.2 ms without propagation. So the product claim is supported by the 5-run data. The single-run threshold in the test is unstable. Per the rules, a failing `verify-qnx` makes the verdict FAIL.

## Claims checked

| Claim | Evidence | Result | Reason |
|---|---|---|---|
| M9.1 skipped, aarch64 not possible | evidence/M9.1/output.txt | OK | "Request requires authorization"; 0 files in pkgs; BLOCKERS.md entry. Marked `[-]` with reason |
| M9.2 pipelined reads, 22/22 | evidence/M9.2/output.txt, regress-summary.txt, uname-target-a/b.txt | OK | Device reads unchanged (20 readings, counter 0->20, no PREAD; /dev/zero 100 reads -> 100 device reads), 4 MiB hashes equal, `-R` control passes. Full-suite summary shows all tests passing. My own run: M9.2 22/22 |
| VIDEO.1 priority caption 4.2 ms vs 12.9 ms, unloaded 5.1 ms | evidence/AUDIT.2/output.txt lines 63, 86, 88, 95 | OK | medians 4244, 12944 and idle 5074 us match; QEMU label present |
| VIDEO.2, .3, .5 drawn scenes, charts, end card | evidence/VIDEO.2/ .3/ .5/ (png, output, date) | OK (host-verified) | files exist, labelled host-verified; chart values from committed data files |
| VIDEO.4 demo scripts re-recorded on QNX, M6.1 13/13, M8.3 13/13 | evidence/VIDEO.4/output.txt:20-21, uname-target-a/b.txt | OK | both nodes QNX 8.0.0; my run: M6.1 and M8.3 passed |
| VIDEO.6 voice-over, 137.3 s speech, 29 clips | evidence/VIDEO.6/output.txt | OK (host-verified) | slots fit, SRT sentences match DEMO_SCRIPT |
| VIDEO.7 2:46, 1920x1080, 2.7 MB, 195 frames | evidence/VIDEO.7/output.txt, visual-review.md | OK (host-verified) | ffprobe duration 00:02:46.00, H.264 1920x1080, 2739570 bytes, edge and private-data checks PASS |
| M5.3 priority before/after (PLAN [x]) | tests/qnx/M5.3.sh:59, logs/review/01/M5.3/output.txt | FAILED | test fails on re-run, see above. Item unticked |
| M3.1-M8.3, AUDIT.2-4, other PROGRESS lines | evidence/<id>/ | OK | the claimed tests passed again in my full run (M3.2 23, M4.2 27, M5.1 11, M5.2 24, M7.2 21, M7.3 22, M8.1 4, M9.2 22 and so on) |
| AUDIT.1, AUDIT.5-7 | docs/PLAN.md | OK | correctly left unticked (re-opened after M9) |
| Progress times | scripts/check_progress_times.sh | OK | no line later than its commit; VIDEO and M9.1 evidence dates (20:41-20:47) precede commits aba1723 (20:45) / 80eb0d4 (20:47:45) or match the run times |
| No TODOs in src/ | grep | OK | none |

## Not re-checked this round

- README, LIMITATIONS and DEVPOST wording were not re-read line by line. `make verify-host` passed, and `make docs-check` was not run by me. The M9.3 use-case check (`tests/host/test_usecase.sh`, 5/5) ran inside `verify-host`.
- aarch64 (M9.1) is skipped, so no cross-architecture run exists. This is stated honestly in BLOCKERS.md.

## Required fix

- M5.3: make the "before" check robust (repeat and use the median, or a margin the AUDIT.2 data supports), then re-run M5.3 and `make verify-qnx`. Added to the Review fixes section of docs/PLAN.md.
