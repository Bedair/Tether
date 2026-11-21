Verdict: FAIL

Date: 2026-11-21 (from `date`: 16:02 at start; verify-qnx finished later the same day)

## What I ran
- `make verify-host`: exit 0, "verify-host: OK" (policy corpus replay 661 inputs, proto 236, both 20 s libFuzzer runs clean).
- `make verify-qnx EVIDENCE_ROOT=logs/review/02`: exit 1. Both nodes answered. M1.3, M2.3, M3.1-M3.5, M4.1-M4.4,
  M5.1, M5.3, M5.4, M6.1, M7.1 and M7.2 all passed. **M5.2: 22 passed, 1 failed.**
  Failing line: `FAIL: requests beyond the window waited on A (28 waits), none is left`
  (logs/review/02/M5.2/output.txt:15). The test needs >= 32 waits (tests/qnx/M5.2.sh:53).
- Re-ran `make verify-qnx TESTS=M5.2 EVIDENCE_ROOT=logs/review/02b`: same check failed again, with 0 waits. So it is
  not a one-off: the committed evidence/M5.2 shows 32 waits, and the result now varies from 32 to 28 to 0.
  I did not investigate the cause (timing-dependent test, or a regression after M7.2).
- `scripts/check_progress_times.sh`: "progress-times: OK".
- `grep -rnE 'TODO|FIXME' src`: no matches.
- evidence/ untouched; `git status --short` was clean before my REVIEW.md and PLAN.md edits.
- Evidence scan: every folder has commands.txt, output.txt, date.txt except M6.3 (its output is in quickstart-run.txt;
  minor). All QNX folders have uname-target*.txt, 53 files match "QNX.*8.0.0". Host-only folders (M1.1, M1.4, M1.5,
  M2.1, M2.2, M2.3-host, M4.4-coverage, M6.4) have no target uname, correct for host-verified labels.
- Date spot checks: evidence date.txt of M7.2 (15:56), M5.2 (12:50), M4.4 (12:26) are earlier than their commits
  (15:58, 13:01, 12:28).
- Not done: I did not open every evidence file for every line. Lines marked "(sampled)" were checked on numbers; the
  rest on file presence and the green re-run.

## Claims checked
| Claim | Evidence | Result | Reason |
|---|---|---|---|
| M0.1-M0.8 | evidence/M0.*, docs/M0_RESULT.md | OK (not re-derived) | Folders complete; uname present. |
| M1.1-M1.5 | evidence/M1.* | OK | verify-host and M1.3 (26/26) re-run green. |
| M2.1 protocol, 274 checks | evidence/M2.1 | OK | verify-host re-ran the unit tests. |
| M2.2 fuzz 30 min | evidence/M2.2 | OK (sampled) | Verified in the earlier review pass; corpus replay re-run now. |
| M2.3 policy, qnx 31/31 | evidence/M2.3 | OK | Re-run green. |
| M3.1-M3.4 | evidence/M3.1-M3.4 | OK | Re-run: 25, 21, 7, 15 passed. |
| M3.5 remote p50 4765 us vs local 23 us | evidence/M3.5/output.txt:28,30 | OK | Raw: p50=4765 and p50=23. The earlier [REVIEW] item is fixed; ticked. |
| M4.1-M4.4 | evidence/M4.* | OK | Re-run: 16, 27, 16, and M4.4 passed. M4.2 5000-request flood ok=1078 EAGAIN=3922 and 8 kept/32 closed match output. |
| M5.1 verdict 573.9-624.2 ms, recovery 308.1-361.4 ms | evidence/M5.1/cut-runs.txt | OK | Min/max of the 10 raw runs match; the re-run also passed 11/11. |
| M5.2 failure tests, 64 concurrent clients | evidence/M5.2, tests/qnx/M5.2.sh:53 | **FAILED** | Window-wait check fails on re-run (28 and 0 waits, needs >= 32). Item unticked. |
| M5.3 priority: idle p30 5292, [10,40] p10 9968 / p30 4448, [10,10] 20457 / 20408 us | evidence/M5.3/output.txt | OK | Numbers match raw rtt files and output. |
| M5.4 bench: read64 p50 1306 p99 3214 vs local 2; 20.8 MiB/s; detect 518-581; recover 255-316 ms | evidence/M5.4/bench | OK | All match the raw files. |
| M6.1 CLI | evidence/M6.1 | OK | Re-run 13/13. |
| M6.2 dashboard | evidence/M6.2 | OK (sampled) | Files present, uname present. |
| M6.3 README quickstart | evidence/M6.3/quickstart-run.txt | OK (minor) | No output.txt; output is under another name. |
| M6.4 evidence map | evidence/M6.4 | OK | Part of docs-check; the host test ran in verify-host. |
| M7.1 aarch64 build, layout test 448 checks | evidence/M7.1 | OK | Re-run 14/14. The aarch64 part is build only, as labelled. |
| M7.2 secpol confinement | evidence/M7.2 | OK | Re-run 21/21. But PROGRESS says the full suite was 18/18 with the policy; M5.2 fails now. |
| THREAT_MODEL rows 2 and 4 cite M5.2 proofs | docs/THREAT_MODEL.md | AT RISK | They cite the 64-client result of M5.2, which fails the re-run. |
| No TODOs in src/ | src/ | OK | grep empty. |
| README, LIMITATIONS, DEVPOST claims | - | Not checked in depth | DEVPOST is not written yet (M8 open). |

## Actions
- Added a [REVIEW] line to docs/PLAN.md about the M5.2 failure and unticked the M5.2 item.
- Ticked the earlier [REVIEW] line about M3.5 (PROGRESS now says 4765 us and 23 us).
