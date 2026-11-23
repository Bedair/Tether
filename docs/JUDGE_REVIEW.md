# Judge-style review (AUDIT.5)

Rewritten 2026-11-23 by a fourth, fresh audit session that did not write the code, after M9 (new video,
read-ahead, use case) and after its own cold-boot run: clean checkout and quickstart 67 s, full suite
22 of 22, `make bench`, the read-ahead before/after (5+5 runs) and 30 minutes of fuzzing per decoder
(`evidence/AUDIT.1/session4/`). Earlier versions (2026-11-22, sessions 1-3) are in git history. Criteria
from docs/CONTEST_CHECKLIST.md: four equal criteria, plus the QNX-specific-technologies and codelab
bonuses. Scores are 1-10 and are this reviewer's judgement, not a measurement.

## Scores

| Criterion | Score | Reasons |
|---|---|---|
| Technological Implementation | 8 | Genuinely built with qcc 12.2.0 and run on QNX 8.0: 22 two-node tests pass after a cold boot (`evidence/AUDIT.1/session4/suite/`), as in three earlier audit sessions. A real resource manager (directory attach, deferred replies, unblock handling, combined messages, `io_notify`), TLS 1.3 mutual auth with the SDK's OpenSSL, fuzzed decoders, and now read-ahead that is limited to regular files and tested to never take device data early (M9.2 22/22). Minus: QEMU x86_64 only; the aarch64 node could not be built without a myQNX login (M9.1, BLOCKERS.md), so the cross-architecture claim rests on host unit tests of the wire format. |
| Design (complete product) | 8 | One binary with two roles, a policy file with a validator and actionable errors, CLI (`status`, `ls`, `ping`, `keygen`, `fingerprint`, `check-policy`, `audit`), `.status` file, host dashboard, quickstart of 23-24 s (nodes up) and 67-69 s (cold, re-measured 67 s), docs for protocol, policy, limits, threat model and a security policy. The new use case shows a complete two-board policy pair that `make verify-host` validates. Minus: deployment beyond the two test nodes is manual (keys, policies, security-policy rules per peer). |
| Potential Impact | 6 | A sourced gap (Qnet discontinued with no listed replacement; users miss it) and a concrete, worked use case (a robot's compute board using its sensor board's driver and files, with the exact policies). Read-ahead removes the worst throughput limit for files (2.4 -> about 42 MiB/s with 4 KiB reads on QEMU). Minus: no real hardware and no adoption; every number is a QEMU guest time; each device operation still costs one network round trip (about 1.3-1.4 ms p50 on QEMU (`evidence/AUDIT.1/session4/bench/summary.txt`)). |
| Innovation | 7 | Not a new idea (it is Qnet's), but the answers are new for QNX 8.0: the exporting node maps each authenticated peer to an unprivileged local user; the client's priority is carried across the link (median p50 4.2 ms against 20.0 ms under load, 5+5 runs; this session 4424 against 19301 us); bounded failures with distinct errors; remote `select`/`poll`/`ionotify` as a bounded long-poll; a kernel-enforced second fence with a security policy, shown off against on. |
| Bonus: QNX-specific technologies | 8 | Resource-manager framework throughout, `_NTO_MI_UNBLOCK_REQ`, `procmgr` abilities with `on -A` subranges, priority propagation, `iofunc_notify*`, slog2, security policies (`on -T`, `secpolpush`, `allow_attach`) off against on (AUDIT.3), image tools in tests. The README table and docs/EVIDENCE_MAP.md (32 rows, checked by `make docs-check`) name files, functions and output lines for automated analysis. |
| Bonus: Codelab | 8 | docs/CODELAB.md teaches a real QNX 8.0 task in three steps; every command and output comes from a QNX run (M8.1 4/4 this session), kept in sync by `make docs-check`. Minus: x86_64 QEMU only; the reader needs `sudo` on the target. |

The video (2:46, 1920x1080, voice-over, charts drawn from committed data) was checked frame by frame in
VIDEO.7; every caption claim reproduced in this session (docs/CLAIMS_AUDIT.md, "S4:"), so it is unchanged.

## The three weakest points

1. **No real hardware, one architecture.** The Raspberry Pi demo was dropped (human decision, 2026-11-20)
   and the aarch64 QEMU node is blocked on a myQNX login (M9.1). All numbers are QEMU guest times, and the
   guests' clocks run at 0.90-1.00 of real time depending on the boot (0.98 here, `scripts/check_clock_rate.py`).
   Not fixable in the audit; stated in README, BENCHMARKS and LIMITATIONS; the human can unblock M9.1.
2. **Device operations are one round trip each.** Read-ahead helps regular files only (by design: it must
   not consume device data), so a device read, write or devctl still costs about 1.3-1.4 ms p50 on QEMU (`evidence/AUDIT.1/session4/bench/summary.txt`),
   and read-ahead keeps a snapshot that can be stale if B rewrites bytes already read ahead (documented,
   `tetherd -R` turns it off). A protocol change, not an audit fix.
3. **Published figures drift as runs accumulate.** This session found the 64 KiB read-ahead throughput above
   the first set's spread (42.3 against 40.6-41.4 MiB/s), a cut-run count that no longer matched the
   recorded runs, and an audit table whose line numbers were stale after M9.3. Each was a stale quote, not a
   false feature, and is fixed below; claims quoted as single-set figures remain the main maintenance risk.

## Fixed before freeze (this audit)

- README and DEVPOST read-ahead figures now give both measured sets (41.7-41.9 and 41.1-42.3 MiB/s), citing
  `evidence/M9.2-bench/` and `evidence/AUDIT.1/session4/readahead/`; BENCHMARKS has the second set.
- README cut statement updated to the eight recorded runs (ranges unchanged).
- docs/CLAIMS_AUDIT.md renumbered and extended with the M9.2 and M9.3 claims and session-4 values.

## Recorded, not fixed

- Real hardware and the aarch64 node (needs the human: a board or a myQNX login, BLOCKERS.md).
- Pipelining or batching for device operations.
- Security-policy rules are written for the two test nodes; a deployment generates its own
  (docs/SECPOL.md "Limits").
- The video upload and the public repository are human steps (13-14 Dec).
