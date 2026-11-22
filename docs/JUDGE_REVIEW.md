# Judge-style review (AUDIT.5)

Written 2026-11-22 by audit sessions that did not write the code (revised by a third, fresh session after
its own cold-boot run, `evidence/AUDIT.1/session3/`), after re-running the full suite, the
benchmark, the priority comparison (AUDIT.2) and the security-policy on/off test (AUDIT.3). Criteria from
docs/CONTEST_CHECKLIST.md: four equal criteria, plus the QNX-specific-technologies and codelab bonuses.
Scores are 1-10 and are this reviewer's judgement, not a measurement.

## Scores

| Criterion | Score | Reasons |
|---|---|---|
| Technological Implementation | 8 | Genuinely built with qcc 12.2.0 and run on QNX 8.0 (21 two-node tests pass after a cold boot, in two audit sessions: `evidence/AUDIT.1/suite/`, `evidence/AUDIT.1/session3/suite/`); a real resource manager with directory attach, deferred replies, unblock handling, combined messages, `io_notify`; TLS 1.3 mutual auth with the SDK's OpenSSL; fuzzed decoders. Minus: QEMU only, and the audit found three real defects that the existing tests missed (readiness starvation beyond the long-poll cap; a deadline `EINTR` from the exporter's bounded call forwarded as `EINTR`, so a retrying client waited two deadlines; a broken clean-checkout step), now fixed and covered. |
| Design (complete product) | 8 | One binary with two roles, policy file with a validator and actionable errors, CLI (`status`, `ls`, `ping`, `keygen`, `check-policy`, `audit`), `.status` file, host dashboard, quickstart measured at 23-24 s (nodes up) and 67-68 s (cold), docs for protocol, policy, limits and threat model. Minus: deployment beyond the two test nodes is manual (keys, policies, security-policy rules per peer). |
| Potential Impact | 6 | A real, sourced gap (Qnet discontinued with no replacement, users miss it) and a credible use (sharing devices between boards without custom networking code). Minus: no real hardware or field use; all numbers are QEMU guest times (about 1.2-1.9 ms per remote operation, 19.1-21.7 MiB/s with 64 KiB reads); the case rests on argument, not adoption. |
| Innovation | 7 | Not a new idea (it is Qnet's), but the specific answers are new for QNX 8.0: the exporting node maps each authenticated peer to an unprivileged local user, client priority carried across the link (5 of 5 runs: p50 4.2 ms against 20.0 ms under load), bounded failures with distinct errors, remote `select`/`poll`/`ionotify` as a bounded long-poll, a kernel-enforced second fence with a security policy. |
| Bonus: QNX-specific technologies | 8 | Resource-manager framework throughout, `_NTO_MI_UNBLOCK_REQ`, `procmgr` abilities with `on -A` subranges, priority inheritance, `iofunc_notify*`, slog2, security policies (`on -T`, `secpolpush`, `allow_attach`) shown off against on (AUDIT.3), image tools in tests. The README table and docs/EVIDENCE_MAP.md name files, functions and output lines for automated analysis. |
| Bonus: Codelab | 8 | docs/CODELAB.md teaches a real QNX 8.0 task in three steps, every command and output from a QNX run, kept in sync by `make docs-check`. Minus: x86_64 QEMU only; the reader needs `sudo` on the target. |

## The three weakest points

1. **No real hardware; numbers are QEMU guest times.** The Raspberry Pi demo was dropped (human decision,
   2026-11-20). The audit also found that the QEMU guests' clocks run at 0.90-1.00 of real time on this host, depending on the boot (`evidence/AUDIT.1/session3/`: 1.000), and that a
   cold boot can give the two nodes different clock speeds (now checked by `scripts/check_clock_rate.py`).
   Not fixable in the audit; stated in README, BENCHMARKS and LIMITATIONS.
2. **Performance is modest.** One request per read, no read-ahead or pipelining: 2.1-2.6 MiB/s with 4 KiB
   reads and 19.1-21.7 MiB/s with 64 KiB reads on QEMU. Fixable only by new protocol work (read-ahead for
   `reopen: stateless` files), which is a feature, not an audit fix; recorded as "What's next" in the
   Devpost text and in LIMITATIONS.
3. **Claims had drifted from their checks.** Before this audit an unsupported citation ("users call the loss
   a major one"), a single-run bound broken by re-runs (recovery "within 316.3 ms"), a combined source claim
   ("could block forever on a dead node"), an untested limitation that was false (polling in turn), a deadline reported as `EINTR` instead of `ETIMEDOUT` when B's timer won the race (§7c), and a
   README reflow that silently disabled part of the clean-checkout test were all in the repository. Fixed
   in this audit (docs/CLAIMS_AUDIT.md, docs/DECISIONS.md); `make docs-check` now guards the README anchors.

## Fixed before freeze (this audit)

- The claims above corrected in README, DEVPOST, SOURCES, THREAT_MODEL, BENCHMARKS, LIMITATIONS.
- Readiness starvation fixed (`src/tetherd/proxy.c` `armed_to_tail_locked()`, test §7b); deadline `EINTR`
  reported as `ETIMEDOUT` (`src/tetherd/exporter.c` `job_finish()`, test §7c).
- Clock-speed check in `make doctor`, `make verify-qnx` and `scripts/nodes_up.sh`.
- Security policy shown off against on (`tests/qnx/AUDIT.3.sh`).
- README "Why" now says why this works on QNX in particular (one path space of user-space servers).

## Recorded, not fixed

- Real hardware run (needs the human and a board).
- Read-ahead or pipelined reads for throughput.
- Security-policy rules are written for the two test nodes; a deployment generates its own
  (docs/SECPOL.md "Limits").
- The video link and the public repository are human steps (13-14 Dec).
