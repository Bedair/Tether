Verdict: FAIL

Date: 2026-11-21 11:56

## What I ran
- `make verify-host`: exit 0, "verify-host: OK". test_net_link 228 checks, test_policy 139, test_proto 274, 0 failed. Host script tests 3/3, fuzz corpus replay (661 policy, 236 proto inputs) and 20 s libFuzzer runs all clean.
- `make verify-qnx EVIDENCE_ROOT=logs/review/01`: exit 0. M1.3 26/26, M2.3 31/31, M3.1 25/25, M3.2 21/21, M3.3 7/7, M3.4 15/15, M3.5 7/7. Both nodes answered, so nodes_up.sh was not needed. evidence/ was not touched.
- `scripts/check_progress_times.sh`: "progress-times: OK".
- `grep -rnE 'TODO|FIXME' src`: no matches.
- Evidence folder scan: every folder has commands.txt, output.txt and date.txt. QNX folders have uname-target*.txt. Host-only folders (M1.1, M1.4, M1.5, M2.1, M2.2, M2.3-host) have no target uname, which is correct for host-verified labels.
- Not checked in depth: the contents of every uname file. I only grepped for "QNX.*8.0.0". It matched in output.txt or uname-target-a.txt for each QNX folder, but I did not open each file.

## Claims checked
| Claim | Evidence | Result | Reason |
|---|---|---|---|
| M0.1-M0.7 qnx-verified, counts | evidence/M0.* | OK (light check) | Folders complete, dates match 2026-11-20 commits, uname matched. Counts not re-derived. |
| M0.8 GO | docs/M0_RESULT.md | OK (not opened) | Not re-read in this pass. |
| M1.1-M1.5 | evidence/M1.* | OK | Folders complete. verify-host passes now. M1.3 26/26 re-run: 26/26. |
| M2.1 protocol, 274 checks | evidence/M2.1 | OK | verify-host re-ran test_proto: 274 checks, 0 failed. |
| M2.2 fuzz 30 min each, proto 1.02e9 runs, policy 3.0e7 runs, 0 crashes | evidence/M2.2/fuzz_*.log | OK | Logs show 1023759832 and 30014073 runs in 1801 s. Campaign exit codes 0/0. Regression input is in the corpus. |
| M2.2 policy change re-checked on QNX (M2.3 31/31, M3.2 21/21) | logs/review (not evidence/) | OK | My own re-run gave the same counts. |
| M2.3 policy parser, 28 invalid fixtures | evidence/M2.3, M2.3-host | OK | Now 29 fixtures, 31/31 on QNX. PROGRESS line is older and is superseded by the M2.2 line. |
| M3.1 proxy 25/25 | evidence/M3.1 | OK | Re-run 25/25. |
| M3.2 exporter 21/21 | evidence/M3.2 | OK | Re-run 21/21. |
| M3.3 FIFO: 20 held opens ETIMEDOUT at 2 s, reads <= 3 ms, 7/7 | evidence/M3.3/output.txt | OK | ETIMEDOUT min 2000.8 ms, max 2008.1 ms. Normal reads max 3 ms. 7 PASS lines. |
| M3.4 unchanged tools 15/15 | evidence/M3.4 | OK | Re-run 15/15. |
| M3.5 demo-sensor and demo-client, 7/7 | evidence/M3.5 | OK | Re-run 7/7. |
| M3.5 numbers "remote p50 4.9 ms vs local 24 us" | evidence/M3.5/output.txt:28,30 | FAILED | Raw data: remote p50=4765 us (4.8 ms), local p50=23 us. The PROGRESS line does not match. |

## PLAN.md ticks
- M0.1-M0.8, M1 (5 items), M2 (3 items), M3 first four items: consistent with the evidence above.
- M3 "demo-sensor" item: unticked because of the failed M3.5 number claim.
- M4 and later: unticked, nothing claimed.
- docs/DEVPOST.md and README.md do not exist yet. No claims to check, and their tasks are unticked.

## Failed items
1. PROGRESS.md M3.5 latency numbers do not match the raw data (see the table). Added to "Review fixes" in docs/PLAN.md.
