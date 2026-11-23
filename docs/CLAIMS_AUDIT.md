# Claims audit (AUDIT.1)

Every factual or numeric claim in README.md, docs/DEVPOST.md, docs/DEMO_SCRIPT.md, docs/CODELAB.md and
release/captions.srt, the test or source it depends on, and what the audit re-run on 2026-11-22 found.
Audit runs (all on two QEMU QNX 8.0 nodes, QEMU, not representative):

- Cold boot: both VMs powered off, then `scripts/clean_checkout.sh` (whose README quickstart starts them):
  `evidence/AUDIT.1/quickstart-cold/` (and `quickstart-cold-try1/`, the run that found the README anchor
  defect); warm: `evidence/AUDIT.1/quickstart-warm/`.
- Full suite after a cold boot with mismatched clocks: `evidence/AUDIT.1/suite-clock-off/` (19 of 21 pass;
  M3.1 and M3.3 deadline checks fail, cause measured, see docs/DECISIONS.md); after a cold boot with matched
  clocks: `evidence/AUDIT.1/suite/` (21 of 21 pass, `verify-qnx-summary.txt`).
- Benchmark: `evidence/AUDIT.1/bench/` (`make bench`); priority: `evidence/AUDIT.2/`; security policy off/on:
  `evidence/AUDIT.3/`; readiness: `evidence/AUDIT.4/`; fuzzing: `evidence/AUDIT.1/fuzz/`.
- **Session 3** (a third, fresh audit session, same day): both VMs powered off, then
  `scripts/clean_checkout.sh` booted them inside the run (BootTime 14:35:41 and 14:36:05 UTC, guest clocks
  1.000 of real time, `evidence/AUDIT.1/session3/boot-and-uname.txt`), quickstart 69 s, 22/22
  (`session3/quickstart-cold/`); full suite on the current code (with both AUDIT.4 fixes) **21 of 21 pass**
  (`session3/suite/verify-qnx-summary.txt`); `make bench` (`session3/bench/`). The "Reproduced" column
  below gives the earlier audit values; where session 3 differs it is added as "S3:". Not re-run in
  session 3: the 30-minute fuzz campaign (earlier audit run kept, `evidence/AUDIT.1/fuzz/`) and the
  host dashboard (M6.2).
- **Session 4** (a fourth, fresh audit session, 2026-11-23, after M9 changed the docs, the video and the
  read path): both VMs powered off (`session4/cold-stop.txt`), then `scripts/clean_checkout.sh` booted them
  inside the run (BootTime 00:31:54 and 00:32:15 UTC, `session4/boot-and-uname.txt`; guest clocks 0.98 of
  real time, the nodes within 0.19 %, `session4/clock-rate.txt`): clean checkout 0 failures, quickstart 67 s
  (`session4/quickstart-cold/`); full suite **22 of 22 pass** (`session4/suite/verify-qnx-summary.txt`);
  `make bench` (`session4/bench/`); the M9.2 read-ahead comparison, 5+5 alternated runs
  (`session4/readahead/stats.txt`); both decoders fuzzed again for 30 minutes (`session4/fuzz/`). Values
  from this session are marked "S4:"; the line numbers below are those of 2026-11-23.
- External sources re-read on 2026-11-22 (web pages; quotes in docs/SOURCES.md and docs/DECISIONS.md).

Status: **OK** reproduced; **corrected** the text was changed to what was measured or sourced; **removed**.
Rule for single-run QEMU numbers: reproduced when the re-run meets the stated limit and its range overlaps
the claim; corrected when a bound the text states is broken (docs/DECISIONS.md, 2026-11-22).

## README.md

| Claim | Line | Depends on | Evidence | Reproduced | Status |
|---|---|---|---|---|---|
| Built for QNX SDP 8.0, QNX 8.0.0 kernel, qcc 12.2.0, two QEMU x86_64 nodes, no real hardware | 7-10 | `make doctor`, uname | `evidence/AUDIT.1/uname.txt`, every `uname-target-*.txt` | `QNX qnxqemu 8.0.0 ... x86_64`, `QNX qnxqemu-b 8.0.0`; doctor: qcc 12.2.0, gcc_ntox86_64 | OK |
| QNX 8.0 removed Qnet together with io-pkt | 14-15 | discontinuation notice | docs/SOURCES.md | page: "Qnet code was in the io-pkt package, which has been removed"; Alternative N/A | OK |
| QNX lists no replacement | 17 | same page | docs/SOURCES.md | Alternative column "N/A" for Qnet | OK |
| Users call the loss a major one | 17 (old) | HN item 42079460 | — | the item is a 2024 licensing story; no comment mentions Qnet | **corrected**: "users miss it: one hopes QNX brings back 'an incredibly powerful tool'" (Golin blog, quoted verbatim) |
| Qnet: no authentication beyond a claimed user ID (CVE-2017-3891), broadcast discovery, kernel/network-stack coupling, blocking failures | 18-20 | CVE write-up, QNX Qnet docs | docs/SOURCES.md | write-up: Qnet "doesn't authenticate requests and simply fetches a user ID from the incoming connection" | OK (see Sources below) |
| Unchanged `cat`, `ls -l`, `dd`, `od`, `find`, `python3`, devctl client work on /net | 27-29 | `tests/qnx/M3.4.sh`, M3.5 | `evidence/AUDIT.1/suite/M3.4/` | 15/15, M3.5 7/7 | OK |
| Supported ops incl. combined messages | 28-29 | M3.1 §2 | `evidence/AUDIT.1/suite/M3.1/` | 25/25 | OK |
| `resmgr_attach(_RESMGR_FLAG_DIR)`, deferred replies, one slow remote never blocks the others, `_NTO_MI_UNBLOCK_REQ` | 30-33 | M3.1 §2-3, M3.2 §6, M3.3 | `evidence/AUDIT.1/suite/M3.2/`, `M3.3/` | slow device: 32 ETIMEDOUT at 2004.7-2356.8 ms, 8 EAGAIN in 10.3-39.1 ms, link stays up; held FIFO opens: normal reads answer meanwhile (M3.3 7/7) | OK |
| No kernel changes, no network-stack modules, ordinary sockets | 32-33 | M1.3, M4.4 | `evidence/AUDIT.1/suite/M1.3/`, `M4.4/` | user-space binaries deployed over SSH to the unmodified image; tetherd holds only TCP sockets | OK |
| Proxy uid `tether` with only PATHSPACE; exporter only setuid/setgid for mapped users; worker as mapped user; root never forwarded | 34-37 | M3.1 §1, M3.2 §1, §5, M4.2 §7 | `evidence/AUDIT.1/suite/M3.1/`, `M3.2/`, `M4.2/` | all pass | OK |
| Security policy: proxy attaches only its peers' paths, exporter only mapped uids, no typed local services, even as root or with a wrong policy.yaml | 38-41 | M7.2, AUDIT.3 | `evidence/AUDIT.1/suite/M7.2/`, `evidence/AUDIT.3/` | M7.2 21/21; AUDIT.3: each of the three actions succeeds with the policy off and fails with it on, same binary (13/13) | OK |
| TLS 1.3 only, mutual auth, pinned SHA-256 fingerprints, OpenSSL shipped with QNX 8.0; identity from the certificate | 42-44 | M4.1, M4.2 §3, M0.6 | `evidence/AUDIT.1/suite/M4.1/`, `M4.2/` | 16/16, 27/27 (TLS 1.2 refused, no-cert refused, same-CN unpinned cert refused, forged HELLO name ignored) | OK |
| Deny by default; limits; at most 8 pending handshakes; one session per peer; audit to file and slog2 | 45-47 | M3.2, M4.2 §4-6, M4.3 | `evidence/AUDIT.1/suite/M4.2/`, `M4.3/` | 40 idle TCP connections -> 8 kept; second session refused; flood 5000 -> ok=1059 EAGAIN=3941; file=slog2 records (16/16) | OK |
| ETIMEDOUT / EINTR / EHOSTDOWN / ENOTCONN; stateless reopen | 48-50 | M3.1 §3, M4.1 §4, M5.2 §2 | `evidence/AUDIT.1/suite/M3.1/`, `M5.2/`, `session3/suite/` | pass with matched clocks (S3: M3.1 25/25, M5.2 24/24; a deadline that B's timer reached first had been reported as `EINTR`, fixed in AUDIT.4, M7.3 §7c); ETIMEDOUT came early (1910-1960 ms) on the boot with mismatched clocks (`suite-clock-off/`), an environment fault now detected by `scripts/check_clock_rate.py` | OK |
| Link cut detected in 518-581 ms; first request after the link returns within 255-316 ms | 50-52 | M5.4 bench | `evidence/AUDIT.1/bench/summary.txt`, `evidence/AUDIT.1/suite/M5.1/` | bench: 479.9-582.6 ms, 176.1-342.6 ms; M5.1: 511.1-574.8 ms, 283.2-397.9 ms; S3 bench 558.0-606.7 / 291.3-345.5 ms, S3 M5.1 497.1-565.9 / 230.6-301.2 ms | **corrected**: "479.9-624.2 ms ... within 397.9 ms (60 silent cuts in six recorded runs; limits 700 ms and 1 s)"; S3 inside the range S4: bench 562.2-591.0 / 297.4-325.0 ms, M5.1 520.9-573.3 / 254.4-305.3 ms, inside the range; OK (count updated to "80 silent cuts in eight recorded runs", ranges unchanged) |
| Priority-30 remote read p50 4.4 ms with propagation, 20.4 ms without | 53-56 | M5.3 (one run) | `evidence/AUDIT.2/stats.txt` | 5+5 alternated runs: median 4244 us (4159-4357) vs 20009 us (14589-20153); p99 6822 vs 22958 us; S3 M5.3 single run: 4571 vs 20186 us (with-propagation p50 above the AUDIT.2 spread on this boot; the claim is attributed to `evidence/AUDIT.2/` and the effect holds) | **corrected** to the medians and spread (the single run lies inside the spread) S4 M5.3 (median of 3 rounds): 4424 vs 19301 us, the effect holds; OK |
| CLI status/ls/ping/keygen/fingerprint/check-policy/audit, `.status`, host dashboard | 61-63 | M6.1, M6.2 | `evidence/AUDIT.1/suite/M6.1/`, `evidence/M6.2/` | M6.1 13/13; dashboard host-verified in M6.2 (not re-run) | OK |
| Quickstart: 24 s with nodes running, 67 s with both VMs off | 165-167 | `scripts/clean_checkout.sh` | `evidence/AUDIT.1/quickstart-warm/`, `quickstart-cold/` | 23 s, 68 s (first cold run failed: README anchor defect, fixed); S3 cold 69 s | **corrected** to "23-24 s ... 67-69 s" S4 cold 67 s; OK |
| Node A commands: hello.txt from B, status up, ls of B's exports, demo client read, CALIBRATE refused | 169-177 | clean checkout §4 | `evidence/AUDIT.1/quickstart-cold/output.txt` | all 5 checks pass | OK |
| Evidence map: 32 rows checked by `make docs-check` | 184-187 | `scripts/check_evidence_map.py` | `make docs-check` | "evidence-map: OK (32 rows)" | OK |
| QNX technology table (resmgr, unblock, abilities, devctl, priority, io_notify, secpol, slog2, OpenSSL, image tools) | 189-201 | tests named in the table | `evidence/AUDIT.1/suite/` | every named test passes (21/21); io_notify also `evidence/AUDIT.4/` | OK |
| Limits: no mmap, interrupts, kernel-message forwarding, real-time guarantee, certification; readiness is a long-poll with documented limits | 204-206 | design; M7.3 | `evidence/AUDIT.4/coverage.md` | the long-poll limits are now all tested; one was false before the fix (§7b) | OK (after the AUDIT.4 fix) |
| Throughput 20.8 MiB/s with 64 KiB reads | 207-211 (old) | M5.4 bench | `evidence/AUDIT.1/bench/summary.txt` | 21.7 MiB/s; S3 19.1 MiB/s | **corrected** to "19.1-21.7 MiB/s ... in three benchmark runs" (S3 broke the single-run figure) replaced in M9.2 by the read-ahead sentence (next row) |
| Read-ahead: regular files read-only are read up to 4 x 64 KiB ahead with positional requests; devices, FIFOs, other servers never; a single read returns at most 64 KiB | 57-59, 207-211 | M9.2 | `session4/suite/M9.2/` | 22/22 (20 device reads -> exactly 20 readings, no PREAD on B; `/dev/zero` 100 reads -> 100 device reads; sequential and random reads equal B's bytes) | OK |
| Remote file reads from 2.4 to 41.9 MiB/s (4 KiB) and from 20.2 to 41.1 MiB/s (64 KiB), medians of 5 alternated runs | 59, 208-209 (old) | `scripts/bench_readahead.sh` | `evidence/M9.2-bench/stats.txt`, `session4/readahead/stats.txt` | S4: 4 KiB 2.4 (2.4-2.5) -> 41.7 (40.8-42.3); 64 KiB 20.7 (20.3-20.9) -> 42.3 (41.5-42.3): the 64 KiB read-ahead spread does not overlap the first set (40.6-41.4) | **corrected** to both sets: "2.4 to 41.7-41.9 MiB/s" and "20.2-20.7 to 41.1-42.3 MiB/s", citing both evidence folders |
| Use case: both policies are `config/usecase/*.yaml` verbatim and pass `tether check-policy` | 76-123 | `scripts/check_usecase.py`, `tests/host/test_usecase.sh` | `make verify-host`, `make docs-check` | usecase 5/5, docs-check OK (S4) | OK |
| Use case: requests run as the mapped user; calibration refused with `EACCES` and audited; a read past the export's deadline gets `ETIMEDOUT`; a cut reported within about 0.6 s; a `reopen: stateless` handle reopens after the link returns; priority carried, clamped per export | 125-143 | M3.2, M4.2, M4.3, M3.1, M5.1, M5.2, M5.3 (on the two test nodes; the robot is illustrative) | `session4/suite/` | all pass; calibrate prints `Permission denied (errno 13)` in the S4 quickstart; S4 verdicts 520.9-591.0 ms | OK |
| Codelab: every command and output from a real QNX 8.0 run; docs-check keeps page, code and run in sync | 213-218 | M8.1, `scripts/codelab.py` | `evidence/AUDIT.1/suite/M8.1/` | 4/4 (10 of 10 blocks); docs-check OK | OK |

## docs/DEVPOST.md

| Claim | Line | Depends on | Evidence | Reproduced | Status |
|---|---|---|---|---|---|
| QNX 8.0 removed Qnet with io-pkt | 8-9 | discontinuation notice | docs/SOURCES.md | as above | OK |
| Users call the loss a major one (Hacker News) | 10-11 (old) | HN item 42079460 | — | not supported | **corrected**: "Users want it back" (Golin blog) |
| "Robots and vehicles gain more compute boards" | 11 (old) | — | — | a trend claim with no source in docs/SOURCES.md | **corrected** to a statement of need: "systems built from several boards need it" |
| Qnet trusted the claimed user ID (CVE-2017-3891); broadcast discovery; inside the kernel and network stack | 11-13 | CVE write-up; QNX Qnet security page; Qnet architecture; discontinuation notice | docs/SOURCES.md | user ID: both pages say so (quotes in SOURCES); io-pkt: notice | OK |
| Qnet "could block forever on a dead node" | 13 (old) | OpenQNX 7291, netdiff page | docs/SOURCES.md | the "blocked forever" thread is not a dead-node case; the QNX page says a connect to a dead node succeeds | **corrected**: "connecting to a dead node succeeded" |
| Unchanged programs use B's devices and services as if local (was: `cat`, `ls`, `dd`, `python3`, devctl client); supported ops | 17-18 | M3.4, M3.1 | `evidence/AUDIT.1/suite/` | pass | OK |
| TLS 1.3, mutual auth, pinned fingerprints; identity from the certificate | 20-21 | M4.1, M4.2 | as README | pass | OK |
| Nothing exported unless listed; allowlists; mapped worker; root never forwarded; audit to file and slog2 | 22-24 | M3.2, M4.2, M4.3 | as README | pass | OK |
| ETIMEDOUT/EINTR/EHOSTDOWN/ENOTCONN | 25-26 | M3.1, M4.1, M5.2 | as README | pass | OK |
| "Nothing hangs." | 27 (old) | — | — | universal claim, no test can show it | **removed** |
| No broadcast | 27 | M4.4 | `evidence/AUDIT.1/suite/M4.4/` | 6/6 (tcpdump: all Tether packets unicast TCP) | OK |
| C17, qcc 12.2.0, `_RESMGR_FLAG_DIR`, `_RESMGR_NOREPLY`, `_NTO_MI_UNBLOCK_REQ`, non-root with only path-space ability | 36-38 | code, M3.1 | `src/tetherd/proxy.c`, `evidence/AUDIT.1/suite/M3.1/` | pass | OK |
| Security policy confines it even as root | 38-39 | M7.2, AUDIT.3 | `evidence/AUDIT.3/` | 13/13 | OK |
| Priority travels with the request | 39-40 | M5.3, AUDIT.2 | `evidence/AUDIT.2/` | 6/6 | OK |
| Priority-30 p50 4448 us with propagation, 20408 us without | 44-45 | M5.3 | `evidence/AUDIT.2/stats.txt` | medians 4244 / 20009 us | **corrected** to the 5+5 medians |
| Cut detected in 518.2-581.0 ms, first request within 316.3 ms, 20.8 MiB/s | 47-52 | M5.4 bench | `evidence/AUDIT.1/bench/summary.txt` | 479.9-582.6 ms, within 342.6 ms, 21.7 MiB/s; S3 558.0-606.7 ms, within 345.5 ms, 19.1 MiB/s | **corrected** to three benchmark runs: "479.9-606.7 ms ... within 345.5 ms ... 19.1-21.7 MiB/s" (S3 broke the two-run bounds) S4 bench 562.2-591.0 ms, within 325.0 ms: inside the quoted three-run bounds; OK |
| `TimerTimeout()` bounds only the first kernel call of `open()`; opens on bounded threads, late handle closed | 56-57 | M0 lesson 5, M3.3 | `evidence/AUDIT.1/suite/M3.3/` | 7/7 | OK |
| Plain TCP took seconds to notice a cut | 58 | M0.5 | `evidence/M0.5/` | 3.1-20 s in M0.5 (spike, not re-run: the spike's plain-TCP mode is no longer built) | OK (historic measurement, evidence committed) |
| Typed processes need `network/jailroot` for `socket()`; found with `secpolmonitor` | removed in M9.3 | M7.2, docs/SECPOL.md | `evidence/AUDIT.1/suite/M7.2/` | typed tetherd runs only with the rule in the policy (21/21) | no longer in DEVPOST (sentence dropped in M9.3 for the word limit; still true, S4 M7.2 21/21) |
| Every feature has a QNX 8.0 test with `uname -a` from both nodes; checked map | 62 (map sentence removed in M9.3) | verify-qnx, docs-check | `evidence/AUDIT.1/suite/*/uname-target-*.txt` | yes; evidence-map OK (32 rows) | OK |
| Read-ahead for files, never for devices; compute/sensor-board example | 28-32 | M9.2, M9.3 | `session4/suite/M9.2/` | 22/22 | OK |
| Read-ahead raised 4 KiB reads from 2.4 to 41.9 MiB/s | 51-52 | `scripts/bench_readahead.sh` | `evidence/M9.2-bench/stats.txt`, `session4/readahead/stats.txt` | S4 2.4 -> 41.7 MiB/s (spreads overlap) | **corrected** to "41.7-41.9 MiB/s" with both sets, to match the README (596 words) |
| Decoders fuzzed 30 minutes each, no crashes | 63 | M2.2 | `evidence/AUDIT.1/fuzz/` | 1801 s each, 0 crashes | OK S4 re-run (`session4/fuzz/`): 1801 s each, proto 685289466 runs, policy 27202763 runs, exit 0, no crash files; OK |

## docs/DEMO_SCRIPT.md and release/captions.srt (video re-made in VIDEO.1-7, 2026-11-22)

Each caption sentence is also spoken (voice-over) and checked against this table by
`scripts/check_video_frames.py` (`evidence/VIDEO.7/`). Terminal scenes: real runs on QNX 8.0, transcript
`evidence/M8.3/` (13/13). Timeline 2:46 (`evidence/VIDEO.7/`). QEMU, not representative.

| Claim (caption sentence, verbatim) | Depends on | Evidence | Line | Reproduced | Status |
|---|---|---|---|---|---|
| "A robot may have a compute board and a sensor board." | example, no claim | - | - | - | no claim |
| "Qnet let a QNX program on one board use the other board's devices as if they were local." | Qnet architecture docs | docs/SOURCES.md (Qnet architecture 6.4.1) | - | as the source | OK |
| "QNX 8.0 removed Qnet, which had documented security weaknesses." | QNX 8.0 discontinuation notice; Qnet security docs, CVE-2017-3891 | docs/SOURCES.md | - | as the sources | OK |
| "So on QNX 8.0, the compute board can no longer simply open the sensor board's devices." | follows from the removal (no /net path space without Qnet) | docs/SOURCES.md (discontinuation notice) | - | as the source | OK |
| "Tether brings the idea back, done safely." | summary of the rows below | - | - | - | OK (summary) |
| "An unchanged app talks to a QNX resource manager." | M3.1 proxy (resmgr_attach at /net/<node>), M3.4 unchanged tools | `evidence/M3.1/`, `evidence/M3.4/`, `evidence/M8.3/` | - | pass | OK |
| "A mutually authenticated TLS 1.3 link carries each request to node B, where the exporter checks its policy and acts as an unprivileged user." | M4.1 (TLS 1.3, mutual auth, pins), M3.2 (allowlists, worker as mapped user) | `evidence/M4.1/`, `evidence/M3.2/` | - | pass | OK |
| "Here are two QEMU nodes, both running QNX 8.0." | scene 01-nodes `uname -a` | `evidence/M8.3/` | - | both `QNX ... 8.0.0` | OK |
| "Node B exports only what its policy lists." | scene 02-export, M3.2 §1-4 | `evidence/M8.3/02-export`, `evidence/M3.2/` | - | `tether ls` lists the 4 exports of `demo/policy-b.yaml.in` | OK |
| "Node A sees the link to B up, and the exports it may use." | scene 02-export | `evidence/M8.3/` | - | `qnxqemu-b up` | OK |
| "Unchanged programs on node A now use node B's devices and files: ls, the demo client, and cat." | scene 03-use, M3.4 | `evidence/M8.3/` | - | pass | OK |
| "There are no kernel changes." | unmodified quick-start image; user-space binaries only (M1.3) | `evidence/M1.3/` | - | pass | OK |
| "Node B decides every permission." | M3.2, M4.2 | `evidence/M3.2/`, `evidence/M4.2/` | - | pass | OK |
| "A devctl that is not on the allowlist, a path that is not exported, and a certificate that is not pinned are all refused." | scene 04-deny, M4.2 §1,§3 | `evidence/M8.3/` | - | 3 refusals shown | OK |
| "Every denial is logged." | scene 04-deny, M4.3 | `evidence/M8.3/04-deny`, `evidence/M4.3/` | - | 3 audit lines | OK |
| "Now a silent link cut." | scene 05-cut (pf drops every packet from B) | `evidence/M8.3/` | - | - | OK |
| "Heartbeats detect it, a request during the cut fails with a clear error, and the link recovers by itself." | scene 05-cut, M5.1 | `evidence/M8.3/`, `evidence/M5.1/` | - | `EHOSTDOWN`, then `first read ok` | OK |
| "Measured on QEMU, not representative." | label | - | - | - | OK |
| "A remote read takes about 1.3 ms at the median, against microseconds locally." | chart: `evidence/M5.4/bench/summary.txt` | same | - | read 64 B p50 1306 us remote, 2 us local (read 4 KiB 1435 / 2 us) | OK S4 bench: read 64 B p50 1361 us remote, 1 us local; OK |
| "Over ten silent cuts, the link was declared down within 0.6 s, and recovered in about 0.3 s." | chart: `evidence/M5.4/bench/cut-runs.txt` (the 10 runs shown) | same | - | down 518-581 ms, first request 255-316 ms (the separate M5.1 set had 574-624 ms, inside its 700 ms limit; not the set shown) | OK S4 bench: 562.2-591.0 ms, 297.4-325.0 ms; OK |
| "With priority propagation and the same load, a high-priority remote read took 4.2 ms at the median, a low-priority one 12.9 ms." | chart: `evidence/AUDIT.2/output.txt` lines 86, 88 | same | - | median p50 4244 us vs 12944 us over 5 runs | OK S4 M5.3 (aligned load, median of 3 rounds): 4424 vs 19231 us; the low-priority value lies inside the AUDIT.2 spread (9788-20090 us), which depends on the load phase (DECISIONS 2026-11-22), so the caption, citing AUDIT.2, stays; OK |
| "Unloaded: 5.1 ms, so it keeps its latency." | `evidence/AUDIT.2/output.txt` line 63, check line 95 | same | - | idle p50 5074 us; loaded median 4244 us | OK S4: idle 5365 us, loaded 4424 us (within 3 ms, check passes); OK |
| "Each decoder was fuzzed for 30 minutes without a crash." | chart: `evidence/M2.2/fuzz_*.log` | same, `evidence/AUDIT.1/fuzz/` | - | 1801 s each, 0 crash lines | OK S4: 1801 s each, 0 crashes; OK |
| "Tether is pure user space." | THREAT_MODEL row 2, M3.1 | `evidence/M3.1/` | - | pass | OK |
| "Kill it on node B and start it again, and node A reconnects by itself." | scene 06-restart (SIGKILL), M5.2 §3 | `evidence/M8.3/`, `evidence/M5.2/` | - | killed, restarted as uid 900, A up, read ok | OK |
| "Qnet versus Tether: authenticated nodes instead of trusted user IDs, explicit and bounded failures, static peers, and no kernel coupling." | docs/THREAT_MODEL.md rows 1-5 and their tests | as THREAT_MODEL | - | rows passing | OK |
| "A codelab shows how to build a forwarding resource manager on QNX 8.0." | docs/CODELAB.md, M8.1 | `evidence/M8.1/` | - | pass | OK |
| "Tether: Qnet's idea, done safely, for QNX 8.0." | pitch | - | - | - | OK (summary) |
| "Apache-2.0." | LICENSE | LICENSE | - | Apache License 2.0 | OK |

## docs/CODELAB.md

| Claim | Line | Depends on | Evidence | Reproduced | Status |
|---|---|---|---|---|---|
| Every command and output comes from a real QNX 8.0 run | 17-19 | M8.1 + `scripts/codelab.py check` | `evidence/AUDIT.1/suite/M8.1/` | 4/4, 10 of 10 blocks equal | OK |
| The excerpts are the code in `examples/codelab/`, which builds with qcc -Werror | throughout | `make docs-check` | `make docs-check` | OK | OK |
| Stalled read gets `ETIMEDOUT` at the 2 s deadline; a client that gives up after 500 ms gets `EINTR` at once; a second client served at once | 10, 526-537 | M8.1 step 3 | `evidence/AUDIT.1/suite/M8.1/` | same output lines (`2.0 s`, `0.5 s`, `0.0 s`) | OK |
| QNX 8.0 `_IO_STAT` reply status names the stat layout (`_STAT_FORM_T64_2008`) | 261-272 | QNX docs (SOURCES: iofunc_stat), step 2 run | `evidence/AUDIT.1/suite/M8.1/` | `fstat` output in the run as documented | OK |

## Sources

| Claim | Where | Source | Re-read 2026-11-22 | Status |
|---|---|---|---|---|
| Qnet removed with io-pkt, no replacement | README 14-17, DEVPOST 8-9 | QNX 8.0 discontinuation notice | yes: "Qnet code was in the io-pkt package, which has been removed"; Alternative "N/A" | OK |
| Users miss Qnet | README 17, DEVPOST 10-11 | Golin blog; OpenQNX 47580 | yes, quotes in docs/SOURCES.md | OK (corrected from the HN claim) |
| Qnet trusted the claimed user ID; CVE-2017-3891 | README 18-19, DEVPOST 11-12 | samvartaka write-up | yes: "doesn't authenticate requests and simply fetches a user ID from the incoming connection" | OK |
| No authentication beyond a user ID | README 18-19 | QNX Qnet security page (6.6) | yes: "It does no authentication beyond getting a user ID from the incoming connection" | OK |
| Blocking, unbounded failures; dead-node connects | README 19-20, DEVPOST 13 | networked message-passing page (7.1), OpenQNX 7291 | yes: ConnectAttach() succeeds for a dead node, MsgDeliverEvent() unreliable, partial MsgReceive(); a 2012 report of MsgReplyv() blocked forever | OK (DEVPOST wording corrected, see above) |
| QNX staff: the chief architect decided "the cons outweighed the pros" | THREAT_MODEL (not in the audited files) | HN 46398201 | only a summary of the comment was read, it is labelled secondhand in SOURCES | not used in README/DEVPOST |

## Fuzzing

| Claim | Where | Evidence | Reproduced | Status |
|---|---|---|---|---|
| Each decoder fuzzed for 30 minutes, no crashes | DEVPOST 60, video chart-priority caption | `evidence/M2.2/`, `evidence/AUDIT.1/fuzz/` | re-run 1801 s each: proto 874657904 runs, policy 28377532 runs, exit 0, no crash files | OK S4 re-run (`session4/fuzz/`): 1801 s each, proto 685289466 runs, policy 27202763 runs, exit 0, no crash files; OK |
