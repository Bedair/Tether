# Morning report (2026-11-21 session: review and repair only, no new tasks)

## Done and verified this session
- **Policy fuzz crash fixed** (input `bf9122ba` from `wip/2026-11-20`). Root cause: the validator accepted
  `ops: [.., devctl]` with `devctl_allow: []`, because it only checked that the key was there. It was not a
  security hole (run time would deny every devctl), but it broke the validator's own deny-by-default rule.
  Now it is an error with a fix hint (`src/tetherd/policy.c`, devctl_allow parsing).
  - Reproduced with the gcc+ASan/UBSan replay binary (`build/host/fuzz_policy_replay`: abort, rc 134).
  - Regression in three places: `fuzz/corpus/policy/regress-empty-devctl-allow-bf9122ba` (replayed by
    `make verify-host`), unit case `test_regress_empty_devctl_allow` in `tests/unit/test_policy.c`, fixture
    `tests/policy/invalid/29_empty_devctl_allow.yaml`.
  - Before the fix: test_policy had 139 checks, 5 failed. After: 139 checks, 0 failed.
- **M2.2 campaign, 30 min per fuzzer** (`scripts/fuzz_campaign.sh 1800 1800`, 10:48:26 to 11:48:43):
  proto 1,023,759,832 runs, policy 30,014,073 runs, **0 crashes**. Merged corpus committed (proto 236,
  policy 661 files). Evidence: `evidence/M2.2/` (host-verified). M2.2 ticked.
  The campaign script already ran both fuzzers. I raised the policy default from 600 s to 1800 s.
- Policy parser change re-checked on QNX (qcc build, both nodes): M2.3 31/31, M3.2 21/21, written to
  `logs/review/` so the committed evidence was not overwritten.
- `scripts/check_progress_times.sh` OK, `make verify-host` OK (`logs/verify_host_final.log`).

## Plan state
- Ticked on main: M0.1-M0.8, M1 (5), M2.1, M2.2, M2.3, M3 (5). Each has a PROGRESS line and evidence.
- M4 and later: not started on main. The partial M4.1/M4.2 work (plus scratch files) stays on
  `wip/2026-11-20`; reuse it only file by file (`git checkout wip/2026-11-20 -- <path>`).

## Host-verified only
- M1.1, M1.2, M1.4, M1.5, M2.1, M2.2, M0.8 (documents and host checks, as labelled in PROGRESS.md).

## Blocked / needs the human
- Nothing blocked. Not pushed (as instructed); main is 19 commits ahead of origin/main (overnight.sh pushes after a PASS review).
- Optional: delete `wip/2026-11-20` once M4 is redone. Its old M2.2 evidence is replaced by the new run.

## Next three tasks
1. M4.1 TLS 1.3 mutual auth with pinned fingerprints + `tether keygen` (the partial work is on the wip branch).
2. M4.2 negative tests (unknown cert, forged name, denied path/devctl, root mapping, oversize, flood).
3. M4.3 audit log via slog2 and file, `tether audit --tail`.

## Deadline risks
- The M1-M3 target (28 Nov) is met. M4-M5 are due 3 Dec. M5 recovery (first request within 1 s after the link
  returns) is the main technical risk.
- The policy fuzzer is slow (about 17k exec/s, against 570k for proto). Keep an eye on its coverage
  growth: 16k new units in 30 min means it is still finding paths.
