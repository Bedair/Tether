# Tether: project instructions for Claude Code

Tether is an open-source entry for the QNX Global Hackathon (Devpost). It restores the best idea of Qnet,
which QNX 8.0 removed: unchanged programs on one QNX node open `/net/<node>/dev/...` and use devices and
services on another node. It fixes the documented reasons Qnet failed: no authentication, trust in
claimed user IDs, broadcast discovery, kernel and network-stack coupling, and hidden, unbounded failures.

Specification: @docs/PROJECT_SPEC.md
Threat model and the Qnet lessons: @docs/THREAT_MODEL.md
Task list with acceptance checks: @docs/PLAN.md
Contest rules: `docs/CONTEST_CHECKLIST.md` (read at the start of each session). Demo: `docs/DEMO_SCRIPT.md`.
Environment facts (boot, IP, SSH): `docs/VERSIONS.md` (written during setup; keep it current, never delete it).

## Goal

Win. Judges score four equal criteria: Technological Implementation (genuinely builds for and runs on
QNX 8.0), Design (a complete product, not a proof of concept), Potential Impact (credible case, why QNX),
Innovation. Bonus targets: Best use of QNX-specific Technologies, and Best Codelab/Tutorial.
Deadline 15 Dec 2026 20:00 Berlin time. Feature freeze 10 Dec. Release candidate 12 Dec. Human submits 14 Dec.

## Environment

- Host: Ubuntu in WSL2 on Windows. SDP 8.0 in `~/qnx800`; always `source ~/qnx800/qnxsdp-env.sh` first.
  Compiler `qcc` (12.2.0); default target `gcc_ntox86_64`. Use `-Vgcc_ntox86_64` explicitly.
- Target A: QEMU quick-start image, booted with `mkqnximage --run` from `~/qnx800/images/qemu/qemu`,
  normally in tmux session `qnxqemu`. Get the IP with `mkqnximage --getip` (it can change; never hard-code it).
  SSH: `ssh -i ~/.ssh/qnx_qemu_ed25519 qnxuser@<ip>`. Root login is disabled.
- Target B: second QEMU node (`scripts/qemu_b.sh start|stop|ip`, tmux session `qnxqemu-b`). `scripts/nodes_up.sh`
  starts whichever node is down, waits for SSH, syncs both clocks to the host and sets B's hostname.
  `source scripts/qnxenv.sh` gives `ta`/`tb` helpers. Details in `docs/VERSIONS.md`.
- Raspberry Pi tasks are skipped: QEMU only (decided 2026-11-20).
- The image has no graphics. Disk: watch free space on the WSL disk; delete old images and build output.

## Non-negotiable rules

1. **Honest verification.** A QNX task is done only when built with `qcc` AND run on a QNX 8.0 target,
   with evidence in `evidence/<task-id>/` (`commands.txt`, `output.txt`, `uname -a` from the target, date).
   Host-only checks are labelled "host-verified". Never fabricate output, numbers, logs or citations.
2. **Measured numbers only.** Latency, throughput, failure-detection times and fuzzing results come from
   real runs, with the raw data committed under `evidence/`. QEMU numbers are labelled "QEMU, not representative".
3. **Never commit QNX SDK files** (headers, libraries, images, licence files, `~/.qnx`). Reference the SDK
   through `QNX_HOST` and `QNX_TARGET`. Never print or commit SSH private keys or licence keys.
4. **Security code is conservative.** Use OpenSSL (or qcrypto) as shipped with QNX 8.0. Never write your own
   cryptography, never disable certificate checks, never log key material. Default policy is deny.
5. **No employer or customer data.** All examples are invented or public. No automotive OEM content.
6. **Honest scope.** State the limits in `docs/LIMITATIONS.md` and the README: no mmap or shared memory,
   no interrupts, no arbitrary kernel-message forwarding, no real-time guarantee over the network.
7. **Licence:** Apache-2.0, LICENSE file at the root, third-party notices in NOTICE.
8. **Sandbox.** Work only in this repository and the QEMU runtime folders. `sudo -n` on the QNX targets is
   approved (passwordless for `qnxuser`). Never run `sudo` on the WSL host: record the need in `BLOCKERS.md`
   and continue with other tasks (install host tools with `pip --user` or into `~/.local` instead). Never touch Windows files
   outside WSL. No credentials in the repository; `.env` is git-ignored.
9. **Check APIs against the QNX 8.0 docs** before relying on them. Record surprises in `docs/DECISIONS.md`.
10. **The human is the author of record.** Log every design decision with a reason in `docs/DECISIONS.md`.
    No QNX logos or copyrighted media in any asset.

## Work loop

1. Read `PROGRESS.md`, `BLOCKERS.md`, `REVIEW.md`, `docs/PLAN.md`. Run `make doctor` (it stops below 10 GB
   free disk). Run `scripts/nodes_up.sh` so both targets are up.
2. Fix open `[REVIEW]` items in `docs/PLAN.md` first. Then take the first unchecked task whose prerequisites are met. **Respect the M0 gate:** do not start M2 or
   later until `docs/M0_RESULT.md` says GO.
3. Write the test first, then implement. Run `make verify-host`, and `make verify-qnx` for QNX tasks.
4. Tick the task, add one dated line to `PROGRESS.md`, commit.
5. Do not ask questions; decide, log the decision in `docs/DECISIONS.md`, continue.
6. If a task fails twice with different approaches, record it in `BLOCKERS.md` (what failed, what you tried,
   what the human must do) and move to the next independent task.
7. Never stop while unblocked tasks remain. Create `DONE` only when every non-human task is verified.
8. At the end of each session, rewrite `MORNING_REPORT.md`: done and verified (with evidence paths),
   host-verified only, blocked and what the human must do, next three tasks, deadline risks. Under 60 lines.

## Times and partial work

- Every time in `PROGRESS.md`, evidence and reports comes from `date` (for example `date '+%F %H:%M'`) or from
  git commit times, never typed or estimated. `scripts/check_progress_times.sh` (part of `make verify-host` and
  the review) fails any PROGRESS line dated later than its commit.
- Commit finished, verified work only to `main`. Unfinished work left at the end of a session is moved by
  `overnight.sh` to a branch `wip/<date>`; reuse it with `git checkout wip/<date> -- <path>`, never merge it blindly.

## Definition of done

Acceptance check passes and is logged; unit tests pass; `-Wall -Wextra -Werror` clean; no TODOs; docs updated
and every documented command was actually run; QNX evidence saved for QNX tasks.

## Commands (create in M1)

`make doctor` (environment check with fix hints), `make build` (qcc for x86_64; aarch64 later),
`make verify-host` (lint, unit tests, protocol fuzzing on the host), `make verify-qnx` (deploy to targets over
SSH, run integration tests, save evidence), `make bench` (latency and failure-detection runs), `make docs-check`.

## Layout

`src/tetherd/` (C17: proxy resource manager, exporter, protocol, TLS, policy), `src/tether/` (CLI on the target),
`tools/host/` (optional host CLI, Python), `tests/`, `fuzz/`, `bench/`, `examples/` (demo devices and tools),
`config/` (example policies), `spike/` (M0 prototype, kept for the record), `docs/`, `evidence/`, `scripts/`.

## Conventions

C17, `-Wall -Wextra -Werror`, check every return value, bounded buffers everywhere, no unbounded waits.
Small, frequent commits with clear messages; never force-push. **Pushing** to https://github.com/Bedair/Tether
(private since 2026-11-20; the human makes it public on 13 Dec) is allowed only through the pre-push gate
`scripts/prepush_check.sh`, installed as `.git/hooks/pre-push` by `scripts/install_hooks.sh`. It refuses
private keys, QNX SDK or licence files, ELF binaries, files over 5 MB, and any push where `make verify-host`
fails. Never bypass it (`--no-verify`), never force-push. In unattended runs only `overnight.sh` pushes,
after the independent review in `REVIEW.md` says `Verdict: PASS`.
Prefer boring, readable code.
Error messages say what is wrong and how to fix it.
