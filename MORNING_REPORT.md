# Morning report (work session, 2026-11-22 evening)

M9 round: VIDEO.1-7, M9.2 and M9.3 are done and verified; M9.1 is blocked (needs a myQNX login). Not pushed.
The Final audit (AUDIT.1, .5, .6, .7) is re-opened by the plan and is for audit sessions, not this one.

## Done and verified this session
- **VIDEO.1-7 new demo video** (`release/tether-demo.mp4`, 2:46, 1080p, voice; `evidence/VIDEO.1/`-`VIDEO.7/`).
  Restored from `wip/2026-11-22` file by file (code, docs, casts, VIDEO evidence; not the other tasks'
  overwritten evidence), then re-verified: M6.1 and M8.3 13/13 on QNX, all six terminal scenes re-recorded
  on both nodes, voice regenerated from an empty cache, all 13 contact sheets viewed (no defects), frame check OK.
  Found and fixed: Piper's random phoneme durations made the opening overrun its slot on a fresh
  generation (138.6 s vs 137.5 s); duration noise is now 0, and two fresh generations give 137.3 s each.
  `scripts/video_fit.py` checks every slot against its speech, and the captions against the script.
- **M9.2 read-ahead** (qnx-verified, `evidence/M9.2/` 22/22, `evidence/M9.2-bench/`, `evidence/M9.2-fuzz/`).
  New protocol op PREAD (positional read). The OPEN reply flags regular files; the exporter refuses PREAD
  on anything else, so devices are never read ahead (the test checks that the demo sensor's own counter
  matches the client's reads exactly). 5 alternated runs per mode, medians (QEMU, not representative):
  4 KiB reads 2.4 -> 41.9 MiB/s, 64 KiB 20.2 -> 41.1 MiB/s, lseek p50 1401 -> 2 us; other latencies
  unchanged. Protocol fuzz 10 min: 2.9e8 runs, 0 crashes. `tetherd -R` turns it off.
  M4.3 now accepts `op=pread` for a file read: B audits the positional reads truthfully.
- **M9.3 use case** (host-verified, `evidence/M9.3/`). README section "Use case: a robot with a compute
  board and a sensor board" with two committed policies (`config/usecase/`), checked by check-policy and
  quoted verbatim (new `scripts/check_usecase.py` in docs-check). DEVPOST: a short invented-names example;
  the unsourced "systems built from several boards need it" was removed; 590 words.

## Host-verified only
- VIDEO.1-3, 5-7 (render of real QNX recordings), M9.3 (documents), M9.2 fuzzing.

## Blocked / needs the human
- **M9.1 aarch64 QEMU node** (BLOCKERS.md, `evidence/M9.1/`): the SDP has no `startup-qemu-virt`, and the
  Software Center package with it needs a myQNX login. To re-open it, install
  `com.qnx.qnx800.target.driver.virtio.startup`; the mkqnximage command is ready in `evidence/M9.1/commands.txt`.
- [HUMAN] Watch the new video (it now has a voice-over), review claims, YouTube upload, repo public
  13 Dec, Devpost 14 Dec. Pick the category; check the employment contract.

## Next three tasks
1. Independent review of this session (VIDEO restore, PREAD/read-ahead, use case).
2. Audit sessions: AUDIT.1 (claims, now incl. read-ahead numbers and the use case), AUDIT.5 (JUDGE_REVIEW
   still names "no read-ahead" as a weak point), AUDIT.6 (video), AUDIT.7 (cold boot, all suites).
3. M9.1 if the human installs the startup package.

## Deadline risks
- Low. Read-ahead changes the read path of regular files; the full suite passed after it (see PROGRESS).
  `docs/CLAIMS_AUDIT.md` and `docs/JUDGE_REVIEW.md` still describe the old throughput; the audit updates them.
