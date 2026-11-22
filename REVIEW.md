Verdict: PASS

Date: 2026-11-22 11:50 (from `date`). Reviewed commit: 51d4d81 (working tree clean at start).

## What I ran

| Command | Result |
|---|---|
| `make verify-host` | exit 0, "verify-host: OK" (10 host script tests, corpus replay 661 policy + 255 proto inputs, 20 s libFuzzer each, no crash) |
| `make verify-qnx EVIDENCE_ROOT=logs/review/01` | exit 0, "verify-qnx: OK (21 test(s))"; M3.2 23/23, M5.2 24/24, M8.1 4/4, M7.2 21/21, M7.3 18/18, M8.3 12/12, M5.4 5/5, M6.1 13/13, M7.1 14/14, 0 failures. Target `uname -a`: `QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`. evidence/ was not touched. |
| `scripts/check_progress_times.sh` | "progress-times: OK" |
| `grep TODO\|FIXME src/` | no matches |
| Evidence folder scan (all 46 folders) | every folder has commands.txt, output.txt (M6.3 has quickstart-run.txt instead) and a date file; every QNX folder has a target `uname -a` showing QNX 8.0.0. The folders without one are host-only tasks (M1.1, M1.4, M1.5, M2.1, M2.2, M2.3-host, M4.4-coverage, M6.4, M7.3-fuzz, M8.2), labelled host-verified. |

## Claims checked

| Claim | Evidence | Status | Reason |
|---|---|---|---|
| PROGRESS M3.5: remote p50 4765 us, local 23 us | evidence/M3.5/output.txt:28,30 | OK | p50=4765 and p50=23 exactly; the earlier [REVIEW] correction holds |
| M5.1: verdict 573.9-624.2 ms, first request 308.1-361.4 ms, EHOSTDOWN ~500 ms | evidence/M5.1/cut-runs.txt | OK | the summary line and 10 runs match; limits 700 ms and 1000 ms are met |
| M5.3: idle p30 5292, with propagation prio10 9968 / prio30 4448, without 20457 / 20408 | evidence/M5.3/output.txt:7,11,17,18 | OK | numbers identical; labelled "QEMU, not representative" |
| M5.4: read64 p50 1306 / p99 3214 vs local 2; detection 518-581, recovery 255-316 | evidence/M5.4/output.txt:6,7,26 | OK | match |
| M3.2: 40 held reads on slow device -> 32 ETIMEDOUT, 8 EAGAIN under 500 ms | evidence/M3.2/output.txt:47-50 | OK | count=32 (2003-2161 ms), count=8 (10.7-39.5 ms); reproduced in my run (23/23) |
| M5.2 window check (timing-dependent earlier) | evidence/M5.2, logs/review/01/M5.2 | OK | 24/24 in the full run; the earlier failure does not recur |
| M8.1 codelab 2>&1 command and output order | docs/CODELAB.md:303, evidence/M8.1 | OK | 4/4 in my full run (earlier failure fixed) |
| fifo_ebusy kept as a platform observation, BLOCKERS entries closed | tests/qnx/fifo_ebusy.sh, tests/tools/fifo_busy.c, BLOCKERS.md:6,38, evidence/fifo_ebusy | OK | files exist, both entries marked RESOLVED with the reason and evidence path, evidence has uname and date, 0 failures |
| M0.1-M0.7 spike, M0.8 GO | evidence/M0.*, docs/M0_RESULT.md | OK | output.txt, uname and date present in each |
| M1.3, M2.3, M3.1, M3.3, M3.4, M4.1-M4.4, M6.1, M7.1, M7.2, M7.3 | evidence/<id>/ | OK | folder complete; output ends "0 failure(s)"; the checked tests re-ran green |
| M7.2 and M7.3 (select/ionotify, security policy) | evidence/M7.2, M7.3 | OK | both pass in my full run. The AUDIT.3 and AUDIT.4 items are still open in PLAN, so I did not grade the on/off comparison. |
| M8.3 demo scenes, M8.4 clean checkout, M8.5 video | evidence/M8.3-M8.5 | OK | M8.3 12/12 in my run; M8.4 and M8.5 output ends with 0 failures |
| M2.1/M2.2/M2.3/M4.4-coverage/M6.2/M6.4/M8.2 labelled host-verified | evidence/<id>/ | OK | commands and output present; no QNX run claimed beyond the cited qnx folders |
| No TODOs in src/ | `grep` | OK | none |
| THREAT_MODEL row 4 and row 1 test citations | docs/THREAT_MODEL.md vs the evidence above | OK | the numbers I spot-checked (574-624 ms, 308-361 ms, 32/8) match the raw data |

## Not covered (stated honestly)

- I did not re-read every numeric claim in README, DEVPOST and DEMO_SCRIPT. I spot-checked the numbers that recur in THREAT_MODEL and PROGRESS. The remaining ones belong to AUDIT.1 in the Final audit section, which is still open.
- The AUDIT.1-AUDIT.7 items in PLAN are unticked, so DONE is not due.
- I did not re-run `make bench` or the priority runs (AUDIT.2 repeats them).

## Review fixes

The two open [REVIEW] lines in docs/PLAN.md (M8.1 codelab, M3.2 slow-device window check) are verified fixed by the runs above. I ticked them. No new failures were found.
