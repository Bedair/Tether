Verdict: PASS

Date: 2026-11-22 16:13 (from `date`; verify-qnx finished later the same afternoon). Reviewed commit: b2302ff (working tree clean at start).

## What I ran

| Command | Result |
|---|---|
| `make verify-host` | exit 0, "verify-host: OK" (shellcheck, unit tests, 10 host script tests, corpus replay 661 policy + 255 proto inputs, 20 s libFuzzer each, no crash) |
| `make verify-qnx EVIDENCE_ROOT=logs/review/02` | exit 0, "verify-qnx: OK (21 test(s))"; all 21 tests "0 failed" (e.g. M7.2 21/21, M7.3 22/22, M8.1 4/4, M8.3 12/12). Target `uname -a` in logs/review/02: `QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`. evidence/ was not touched; working tree still clean. |
| `scripts/check_progress_times.sh` | "progress-times: OK" (run twice). The AUDIT.7 evidence date (16:12:03) is before its commit (16:13:14). |
| `grep TODO\|FIXME src/` | no matches |
| Evidence folder scan (all folders) | every folder has commands.txt and a date file; output.txt present except AUDIT.1 and AUDIT.4, which keep output in subfolders (suite/, full-run/, session3/) with commands.txt and uname files there. QNX folders have a target `uname -a` showing QNX 8.0.0. Folders without one are the host-only tasks (M1.1, M1.4, M1.5, M2.1, M2.2, M2.3-host, M4.4-coverage, M6.4, M7.3-fuzz, M8.2, AUDIT.5, AUDIT.6), labelled host-verified. |

## Claims checked

| Claim | Evidence | Status | Reason |
|---|---|---|---|
| PROGRESS M3.5: remote p50 4765 us, local 23 us | evidence/M3.5/output.txt:28,30 | OK | p50=4765 and p50=23 exactly |
| AUDIT.2: prio-30 p50 median 4244 us (4159-4357) with propagation vs 20009 us (14589-20153) without; p99 6822 vs 22958 | evidence/AUDIT.2/output.txt:86-87 | OK | PROGRESS numbers match the raw summary lines; labelled QEMU, not representative; 5 runs per mode, alternated |
| AUDIT.2 supporting checks | evidence/AUDIT.2/output.txt:93-96 | OK | three PASS lines (more than 2x lower, within 3 ms of idle, faster than prio 10) |
| AUDIT.3: policy off vs on, same binary | evidence/AUDIT.3/ | OK | folder has commands, date (13:14, before the 13:15 PROGRESS line); re-run of M7.2 in verify-qnx passes 21/21 |
| AUDIT.4: remote readiness tests exist and pass in a full run | evidence/AUDIT.4/ (coverage.md, full-run/) | OK | M7.3 22/22 in my own run too |
| AUDIT.1: claims audit, cold boot, 21/21 | evidence/AUDIT.1/, docs/CLAIMS_AUDIT.md | OK | cold-boot log, session3 suite with uname files (QNX 8.0.0), CLAIMS_AUDIT.md exists; my full run also gave 21/21 |
| AUDIT.5: JUDGE_REVIEW.md with scores | docs/JUDGE_REVIEW.md | OK | host document, labelled host-verified |
| AUDIT.6: video 2:45, 1080p, 1789289 bytes | evidence/AUDIT.6/ | OK | host-verified ffprobe log present; size under 5 MB |
| AUDIT.7: cold boot, host, qnx 21 tests/331 checks, docs-check | evidence/AUDIT.7/ | OK | uname-and-boot.txt and summary present; my independent run reproduces verify-host OK and verify-qnx 21/21 |
| M5.1: verdict 573.9-624.2 ms, first request 308-361 ms | evidence/M5.1/cut-runs.txt | OK | checked in the previous review; M5.1 passes again in this run |
| M0.x to M8.x lines (all other PROGRESS lines) | evidence/<id>/ | OK | folder scan above; QNX tasks show uname QNX 8.0.0; their tests were re-run by verify-qnx and pass |
| PLAN [REVIEW] items (4) | docs/PLAN.md:15-18 | OK | each fix holds: M5.2 (24/24 stable), M8.1 (4/4), M3.2 (23/23) pass in this run |
| No ticked item unfinished | docs/PLAN.md | OK | only the [HUMAN] submission item is unticked; Pi 5 item marked skipped by decision |
| README, LIMITATIONS, DEVPOST claims | docs/CLAIMS_AUDIT.md, `make docs-check` (inside AUDIT.7 and verify-host) | OK | docs-check checks DEVPOST numbers against evidence and URLs against SOURCES.md; I did not re-read every sentence |

## Notes

- Several early PROGRESS lines carry a date without a time (2026-11-20 setup lines). The checker accepts them; they are not later than their commits.
- I did not run `make docs-check` separately; it passed inside the AUDIT.7 evidence and its checks are part of the claims audit.
- No failed claims, so no new [REVIEW] lines were added to docs/PLAN.md.
