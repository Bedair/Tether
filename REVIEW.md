Verdict: FAIL

Date: 2026-11-21 22:53 (from `date`)

## What I ran
- `make verify-host`: exit 0, "verify-host: OK" (10 host script tests, fuzz corpus replay 661 + 255 inputs, 20 s libFuzzer each, no crash).
- `make verify-qnx EVIDENCE_ROOT=logs/review/04`: exit 2. 21 of 22 test suites passed (M2.3 ... M8.3 incl. M5.2 24/24, M7.3 18/18, M7.2 21/21, M8.3 12/12).
  **M8.1 failed 2 checks** (2 passed, 2 failed): the codelab block at docs/CODELAB.md:294 printed
  `catexit status 1` / `: /fwd/missing.txt: No such file or directory` (stderr and stdout of the remote
  ssh session interleaved) instead of the documented `cat: ...` then `exit status 1`
  (logs/review/04/M8.1/output.txt:33-56, 93-96). The test is output-order dependent, so it is flaky or broken.
- `scripts/check_progress_times.sh`: `progress-times: OK`.
- Evidence date.txt vs commit time spot-checked (M7.3, M5.2, M3.5, M8.5): all dates are at or before the commit that added them.
- `grep -rniE 'TODO|FIXME|XXX' src`: no hits.
- Structure scan of every evidence/ folder: commands.txt, output.txt (M6.3 has quickstart-run.txt instead), date.txt
  present; every QNX folder has uname-target-a/b.txt showing `QNX qnxqemu[-b] 8.0.0 ... x86_64`. Host-only folders
  (M1.1, M1.4, M1.5, M2.1, M2.2, M2.3-host, M4.4-coverage, M6.4, M7.3-fuzz, M8.2) have no uname, which is correct
  because they are labelled host-verified.

## Claims checked
| Claim | Evidence | Result | Reason |
|---|---|---|---|
| M0.1-M0.8 spike, qnx-verified | evidence/M0.*/ | OK | files and QNX 8.0.0 uname present |
| M1.x scaffold, doctor, build, verify-host, docs | evidence/M1.*/ | OK | uname/host labels consistent; verify-host re-run passes |
| M2.1-M2.3 protocol, fuzz, policy | evidence/M2*/ | OK | verify-host replay passes; M2.3 re-run on QNX passes |
| M3.1-M3.4 proxy, exporter, FIFO, tools | evidence/M3.*/ | OK | re-run 25/25, 21/21, M3.3 and M3.4 pass |
| M3.5 remote p50 4765 us vs local 23 us | evidence/M3.5/output.txt:28,30 | OK | numbers match raw data |
| M4.1-M4.4 TLS, negative tests, audit, threat model | evidence/M4.*/ | OK | M4.2: ok=1078 EAGAIN=3922, 8 kept/32 closed match; re-run 27/27, 16/16, 6/6 |
| M5.1 detect 573.9-624.2 ms, recover 308.1-361.4 ms | evidence/M5.1/cut-runs.txt | OK | matches the 10 raw runs; re-run 11/11 |
| M5.2 failure tests | evidence/M5.2/output.txt | OK | 0 failures; re-run 24/24 (earlier [REVIEW] flakiness did not recur) |
| M5.3 priority p50 4448/9968/20457/20408/5292 us | evidence/M5.3/output.txt | OK | match; re-run 4/4 |
| M5.4 bench read64 p50 1306 us p99 3214 us; detect 518-581 ms, recovery 255-316 ms | evidence/M5.4/bench/ | OK | match; re-run 5/5 |
| M6.1 CLI | evidence/M6.1/ | OK | re-run 13/13 |
| M6.2-M6.4 dashboard, README quickstart, evidence map | evidence/M6.2-6.4/ | OK | files present; M6.3 output in quickstart-run.txt |
| M7.1 aarch64 build + wire layout | evidence/M7.1/ | OK | re-run 14/14 |
| M7.2 secpol confinement | evidence/M7.2/ | OK | re-run 21/21 |
| M7.3 select/poll/ionotify wake 1503-1504 ms | evidence/M7.3/output.txt | OK | 1504.2 / 1503.2 ms present, 0 failures; re-run 18/18 |
| M8.1 codelab: every command run with output shown | evidence/M8.1/, logs/review/04/M8.1/output.txt | **FAILED** | re-run: 9 of 10 blocks ok, block at CODELAB.md:294 mismatched (stderr/stdout interleave) |
| M8.2 Devpost draft | evidence/M8.2/ | OK | host-verified; docs-check part of verify-host |
| M8.3 demo script, 7 scenes | evidence/M8.3/ | OK | re-run 12/12 |
| M8.4 clean checkout | evidence/M8.4/ | OK | files present, QNX uname present |
| M8.5 video 2:45.00, 1920x1080 | evidence/M8.5/output.txt | OK | ffprobe lines in output show Duration 00:02:45.00, 1920x1080 |
| No TODOs in src | src/ | OK | grep empty |

## Required fixes
See the new [REVIEW] line in docs/PLAN.md ("Review fixes"); PLAN item "Codelab (bonus prize)" was unticked.
The previous two [REVIEW] items are verified fixed (M3.5 numbers correct; M5.2 passed 24/24 in this run).
