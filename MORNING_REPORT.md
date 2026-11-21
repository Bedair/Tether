# Morning report (session ending 2026-11-21 22:38)

Every non-human task in docs/PLAN.md is ticked and verified; `DONE` was created. Not pushed: overnight.sh
pushes after the independent review.

## Done and verified this session
- **M8.5 demo video** (host-verified render of real QNX recordings): the 7 asciinema casts from the two QNX
  8.0 QEMU nodes (`release/casts/`) rendered by `scripts/render_video.py` (pyte + Pillow + imageio-ffmpeg,
  no host sudo) to `release/tether-demo.mp4`: ffprobe 00:02:45.00, H.264 1920x1080, 1.8 MB (git-ignored,
  so it is only on this machine; rebuild with `release/BUILD_VIDEO.md`). Captions are burned in and also in
  `release/captions.srt`. Fixed: scene 6 (committed numbers printed on the host) was labelled "real run on
  QNX"; it now says "committed results of QNX 8.0 runs, shown on the host". Host test 8/8 in
  `make verify-host`. Evidence: `evidence/M8.5/`.
- **M7.3 remote readiness** (qnx-verified, 18/18, `evidence/M7.3/`): unchanged `select()`, `poll()` and
  `ionotify()` on `/net/<node>` paths. The proxy's `io_notify` uses `iofunc_notify*()` and answers from
  remembered readiness (QNX docs forbid `_RESMGR_NOREPLY` there). A new POLL io op (7) waits in `poll()` on
  B until shortly before the deadline. Measured on B's FIFO:
  - wakes at 1503 ms for a write at 1500 ms; ready in 1 ms when data is already there;
  - 6 s without data: not ready, with 4 POLL requests (no busy loop);
  - write-to-wake p50 2.3 ms, max 3.5 ms over 20 runs, vs 0.1 ms locally (QEMU, not representative);
  - B killed during `select()`: the wait ends and the read reports `ENOTCONN`; a killed client leaves nothing.
  - Python's `select.select()` works unchanged.
  - Protocol unit tests and golden bytes added; 10 min proto fuzz, 2.8e8 runs, 0 crashes
    (`evidence/M7.3-fuzz/`).
  - Docs updated: PROTOCOL, LIMITATIONS, POLICY, README, THREAT_MODEL row 4, EVIDENCE_MAP rows 31-32,
    DECISIONS, DEVPOST "what's next".

## Regression
- Full `make verify-qnx` with the new code (`logs/regress4`): 20/21 suites OK.
- M3.2 failed 2 checks once: B's pipe manager answered 10 FIFO opens with `EBUSY`. Re-runs: 5 of 5 pass.
  It is in BLOCKERS.md as an open, intermittent issue. The likely cause is the QNX pipe-manager behaviour
  from M5.2. The independent review may see it again.

## Blocked / needs the human
- Decide on M3.2 (BLOCKERS.md): keep the strict FIFO window check, or move it to `/dev/spike_slow`.
- [HUMAN] Watch `release/tether-demo.mp4` (local file) and check every caption against the footage.
  Then upload to YouTube, make the repo public (13 Dec) and submit on Devpost (14 Dec).
- The demo video does not show M7.3 yet. A readiness scene would need a re-record and a new timeline row.
  Total length must stay under 3:00.
- Contest checklist: pick the category, check the employment contract clauses.

## Next three tasks (if more unattended time is given)
1. Find the cause of the M3.2 `EBUSY` (tracelogger on B during a full run) or move the check to a slow device.
2. Optional demo scene for remote `select()` (with a re-render, still under 3:00).
3. A clean-checkout re-run (`scripts/clean_checkout.sh`) after the M7.3 changes.

## Deadline risks
- Low. Feature freeze is 10 Dec. The rest is human review, upload and submission.
- The MP4 is git-ignored, so the file on this machine is the only copy until it is uploaded.
