# Plan and acceptance checks

Tags: **[HOST]** verifiable on the WSL host. **[QNX]** must be built with qcc and run on a QNX 8.0 target with
evidence. **[HUMAN]** only the human can do it. Tick only after the check passed and is logged in `PROGRESS.md`.

Calendar (Berlin time): M0 by 22 Nov (GO/NO-GO). M1-M3 by 28 Nov. M4-M5 by 3 Dec. M6-M7 by 7 Dec.
M8 by 10 Dec (feature freeze). Release candidate 12 Dec. Submit 14 Dec. Deadline 15 Dec 20:00.
If behind: drop M7 stretch items first, then the priority feature (M5.3). The Pi 5 demo is skipped (QEMU only).

## Review fixes (do first)

Written by the independent reviewer in `overnight.sh` (see `REVIEW.md`). Each line is a claim that failed
re-verification. Fix it, re-run the check, and leave the tick to the reviewer.

- [x] [REVIEW] PROGRESS.md M3.5 line says remote p50 4.9 ms vs local 24 us, but raw data shows p50=4765 us remote and 23 us local; correct the line to the measured numbers (evidence/M3.5/output.txt:28,30)
- [x] [REVIEW] M5.2 check 'requests beyond the window waited on A' fails on re-run: 28 waits (needs >= 32) in the full run, 0 waits when M5.2 is run alone; evidence/M5.2 shows 32, so the test is timing-dependent or the max_inflight window behaviour regressed after M7.2. Fix the cause or the test and re-run `make verify-qnx` (tests/qnx/M5.2.sh:53, logs/review/02/M5.2/output.txt:15, logs/review/02b/M5.2/output.txt)
- [x] [REVIEW] M8.1 codelab check fails on re-run: block at docs/CODELAB.md:294 got `catexit status 1` then `: /fwd/missing.txt: No such file or directory` (stderr of `cat` interleaved with stdout over the merged ssh stream) instead of the documented order. Decided by the human 2026-11-22: use `2>&1` in the codelab command and its expected output, re-run M8.1 and `make verify-qnx` (logs/review/04/M8.1/output.txt:33-56)
- [x] [REVIEW] M3.2 window check (decided by the human 2026-11-22): use a slow demo device (for example `/dev/spike_slow` or the demo sensor in a slow mode, one held read per request) instead of a FIFO for "40 blocked opens -> 32 time out, 8 get EAGAIN". Keep a separate test `tests/qnx/fifo_ebusy.sh` (with `tests/tools/fifo_busy.c`) that documents the FIFO `EBUSY` as QNX pipe-manager behaviour reproduced without Tether, labelled as a platform observation, not a Tether check. Close both EBUSY entries in BLOCKERS.md (resolved, with the reason and the evidence path), log the decision in docs/DECISIONS.md, re-run M3.2, M5.2 and `make verify-qnx`.
- [x] [REVIEW] M5.3 priority test is not stable: on re-run `make verify-qnx` fails 'before: without propagation the priority-30 client is delayed like the others' (p50 7161 vs 4701 us; needs > 2x, the AUDIT.2 runs without propagation gave 14.6-20.2 ms). The single no-propagation run under load is too noisy for a 2x threshold; fix the test (for example repeat and use the median, or a lower margin that the AUDIT.2 data supports) and re-run M5.3 and `make verify-qnx` (tests/qnx/M5.3.sh:59, logs/review/01/M5.3/output.txt:30)

## Final audit (before DONE)

Done only by **audit sessions** (`overnight.sh` audit mode: fresh sessions that did not write the code), after
every other non-human task is ticked. Requested by the human on 2026-11-22. Each item needs evidence in
`evidence/AUDIT.<n>/` (commands.txt, output.txt, target uname -a, date from `date`). Claims that do not
reproduce are corrected or removed everywhere they appear. `DONE` counts only after a review PASS.

- [x] [QNX] AUDIT.1 Claims: list every factual or numeric claim in README.md, docs/DEVPOST.md, docs/DEMO_SCRIPT.md,
      docs/CODELAB.md and release/captions.srt in `docs/CLAIMS_AUDIT.md` (claim, file:line, the test or benchmark
      it depends on, evidence path, reproduced value, status). Boot both nodes cold first (both VMs stopped, then
      `scripts/nodes_up.sh`; see `scripts/clean_checkout.sh` for the cold method), then re-run every such test
      and benchmark. Correct or remove each claim that does not reproduce.
- [x] [QNX] AUDIT.2 Priority (M5.3): at least 5 runs with propagation and 5 without, under identical load,
      alternated. Commit the raw data; report the median and the spread (min-max) of p50 and p99 per mode, labelled
      "QEMU, not representative"; update every document that quotes the result.
- [x] [QNX] AUDIT.3 Security policy (M7.2): a test where the blocked action succeeds with the security policy off
      and fails with it on, on the same node and build, both outputs in the evidence. If it cannot be shown,
      reword the claim to what is shown.
- [x] [QNX] AUDIT.4 Remote select/ionotify (M7.3): confirm the tests exist, cover what the docs claim, and pass in
      a full run; otherwise mark the feature "experimental" in all docs or remove it.
- [x] [HOST] AUDIT.5 Judge-style review in `docs/JUDGE_REVIEW.md`: score 1-10 with reasons against the four
      judging criteria and the QNX-specific-technologies bonus in docs/CONTEST_CHECKLIST.md (and the codelab
      bonus); list the three weakest points; fix what can be fixed before freeze and record the rest.
- [x] [HOST] AUDIT.6 Video: re-render `release/tether-demo.mp4` if any caption or shown claim changed; commit it
      if under 5 MB (the pre-push gate enforces the limit); check duration and resolution with ffprobe.
- [ ] [QNX] AUDIT.7 Final: cold boot of both nodes, then `make verify-host`, `make verify-qnx`, `make docs-check`
      all pass in one sitting; summary in evidence/AUDIT.7/.
      (AUDIT.1 and AUDIT.5-7 passed on 2026-11-22 and were re-opened the same day: M9 changes the video, demo scripts,
      throughput and docs, so the claims audit, judge review (scores updated honestly), video check and final
      run must pass again after M9.)

## M9 Post-audit improvements (requested by the human 2026-11-22; work mode, in this order)

Same rules as everything else: evidence for each task, numbers traceable to evidence/, review/DONE gate.
VIDEO comes first (biggest gain). The Final audit's AUDIT.1 and AUDIT.5-7 are re-opened to run after M9.

- [x] [HOST] VIDEO.1 Scene 6 caption (requested by the human 2026-11-22): the priority claim says exactly what the
      data shows: high-priority p50 vs low-priority p50 under the same load, numbers from evidence/AUDIT.2/ (cite
      the file in release/BUILD_VIDEO.md). Add the unloaded baseline p50 only if the committed data has it and it
      supports "keeps its latency"; otherwise drop those words. Label "QEMU, not representative".
- [x] [HOST] VIDEO.2 New scenes: (a) opening, about 15 s: a sketch of a multi-board robot or zonal system, the Qnet
      problem (QNX 8.0 removed it; documented weaknesses), one sentence on why it matters, each claim with a URL in
      docs/SOURCES.md; (b) architecture diagram: unchanged app -> proxy resource manager -> TLS 1.3 mutual-auth
      link -> exporter policy check -> worker as mapped unprivileged user -> device; (c) closing "Qnet vs Tether"
      table: authentication, permissions, failure behaviour, discovery, kernel coupling, matching
      docs/THREAT_MODEL.md. Drawn locally (SVG or Pillow), no logos, no third-party images.
- [x] [HOST] VIDEO.3 Charts instead of terminal walls of numbers, rendered by a committed script from committed data
      only: remote vs local latency, link-cut detection and recovery times, priority comparison, fuzzing totals.
      Each chart names its source file under evidence/ on screen or in release/BUILD_VIDEO.md; no hand-typed values.
- [x] [QNX] VIDEO.4 Readable terminal scenes: short wrapper scripts `demo/NN-<name>.sh` (for example `demo/03-deny.sh`)
      so no command line is cut off; all setup and sudo done off-screen; no spike_* devices in the demo export
      policy; larger font; no "title card" headers in terminal scenes. Re-record from real runs on both QEMU nodes
      with asciinema; casts committed under release/casts/.
- [x] [HOST] VIDEO.5 Fix the final-frame scaling bug: the end card fills the whole 1920x1080 frame.
- [x] [HOST] VIDEO.6 Voice-over generated locally with an open-source text-to-speech engine (for example Piper or
      espeak-ng, installed without host sudo; no cloud service), text following docs/DEMO_SCRIPT.md, no music.
      Keep burned-in captions and release/captions.srt in sync with the voice. Total length under 2:55.
      Record the engine, voice model and licence in NOTICE and release/BUILD_VIDEO.md.
- [x] [HOST] VIDEO.7 Re-render, extract frames (at least one per second plus every scene change), and check every
      frame for cut-off text, private data (names, e-mail, host paths with the user name, IPs other than the test
      bridge) and claims not listed (with a reproduced value or source) in docs/CLAIMS_AUDIT.md. Log the check in evidence/VIDEO.7/.
- [-] [QNX] M9.1 SKIPPED 2026-11-22 (no QEMU aarch64 startup program in the SDP; the Software Center package
      needs a myQNX login: BLOCKERS.md, evidence/M9.1/). Cross-architecture without hardware: if SDP 8.0 and the installed tools allow it (no new licence,
      no host sudo), build tetherd for aarch64 (`-Vgcc_ntoaarch64le`), make a QEMU aarch64 QNX image in its own
      runtime folder under ~/qnx800/images/ (never touch A's or B's folders; image building for this task is
      approved), boot it on virbr0 with `qemu-system-aarch64` and its own MAC, and run the proxy/exporter between
      it and the x86_64 node in both directions. Verify struct layouts and devctl payloads across architectures
      (demo-sensor devctls, stat, readdir) and record `uname -a` from the aarch64 node. Keep the disk check in
      mind. If it is not possible, record exactly why (command, error) in BLOCKERS.md, log it in DECISIONS.md
      and skip the task (mark it `[-]` with the reason).
- [x] [QNX] M9.2 Throughput: pipeline reads (several requests in flight per handle) and measure before/after with
      `make bench` from real runs (at least 5 runs each, raw data committed, median and spread, QEMU label).
      Read-ahead must never consume data from devices or other stateful files: limit it to regular files or
      exports marked `reopen: stateless`, and test that a device read still returns exactly what the device
      produced. Keep the change only if `make verify-host` and `make verify-qnx` fully pass; otherwise revert it,
      record the measured result and the reason in DECISIONS.md and LIMITATIONS.md.
- [x] [HOST] M9.3 Impact: a concrete use-case section in README.md and docs/DEVPOST.md (a robot with a compute board and
      a sensor board, or a zonal controller sharing a device), showing the exact policy and commands it would
      use. Every factual claim (industry trends, Qnet history) has a URL in docs/SOURCES.md; nothing invented
      presented as fact; DEVPOST stays under the word limit. Checked by `make docs-check`.

## M0 Feasibility spike (gate) — see `spike/SPIKE.md`

- [x] [QNX] M0.1 Root or abilities: find how to run a resource manager on the target (it needs the path-space
      ability). Check `mkqnximage` options for root access or sudo; if a rebuild of the image is needed, do it in
      a copy of the runtime folder. Record the method in `docs/VERSIONS.md`.
- [x] [QNX] M0.2 Local proxy: `spike/loopback_proxy.c` attaches `/net/local` with the directory flag and forwards
      open/read/write/devctl/close to the local path using a worker thread and deferred replies.
      Check: `ls /net/local/dev`, `head -c 16 /net/local/dev/zero | od`, a devctl round-trip on a demo device.
- [x] [QNX] M0.3 Unblock: a client with `TimerTimeout` or a signal while a request is held returns cleanly, and the
      proxy does not hang or leak. Also check combined messages (for example `stat` after open).
- [x] [QNX] M0.4 Second node: start a second QEMU instance (separate runtime folder, own disk) on the same bridge;
      both nodes reach each other over TCP. Record the commands in `docs/VERSIONS.md`.
- [x] [QNX] M0.5 Remote proxy over plain TCP: node A reads `/net/b/dev/...` served by a small exporter on node B.
      Pull the link (stop B's network or the VM): client gets an error within the deadline. Measure round-trip time.
- [x] [QNX] M0.6 TLS: `openssl version` on the target and in the SDK; a TLS 1.3 mutual-auth handshake between
      A and B using the SDK's OpenSSL. If not possible, try qcrypto; document.
- [x] [QNX] M0.7 Credentials: a worker process on B switches to an unprivileged user and its device permissions apply.
- [x] [HOST] M0.8 Write `docs/M0_RESULT.md`: GO or NO-GO with evidence for each item.
      GO needs M0.2, M0.3, M0.5. If M0.6 or M0.7 fail, GO with a documented fallback.
      NO-GO: stop, write the reasons and the alternative (Knot: message-passing hang detector) in BLOCKERS.md.

## M1 Foundations

- [x] [HOST] Repo scaffold: LICENSE (Apache-2.0), NOTICE, .gitignore (SDK files, keys, build output), Makefile.
- [x] [HOST] `make doctor`: SDK env, qcc, QEMU, targets reachable, free disk space, with fix hints.
      Extend the existing `scripts/doctor.sh`; keep its disk check (`scripts/check_disk.sh`: exit 2 and stop
      the run below 10 GB free). Check both nodes' clocks are within 2 s of the host (fix: `scripts/nodes_up.sh`).
- [x] [QNX] `make build` and `make verify-qnx` deploy over SSH (IPs from `scripts/nodes_up.sh`: `logs/ip_a`,
      `logs/ip_b`) and store evidence. `verify-qnx` takes `EVIDENCE_ROOT=` (default `evidence/`) so the
      reviewer can re-run it into `logs/review/` without overwriting evidence. Both must stay non-interactive.
- [x] [HOST] `make verify-host`: lint, unit tests, short fuzz smoke. Required by the pre-push gate.
- [x] [HOST] Create PROGRESS, BLOCKERS, DECISIONS, SOURCES, LIMITATIONS, PROTOCOL docs.

## M2 Protocol and policy

- [x] [HOST] Protocol encoder/decoder with strict bounds; unit tests; `docs/PROTOCOL.md`.
- [x] [HOST] Fuzz the decoder on the host for at least 30 minutes; fix every finding; commit the corpus and result.
- [x] [HOST] Policy parser and validator (`tether check-policy`) with actionable errors; 20 invalid fixtures.

## M3 Core proxy and exporter

- [x] [QNX] Proxy: directory attach per peer, all v1 operations, combined messages, deferred replies, deadlines.
      Default start is non-root: `sudo on -u tether -A nonroot,allow,pathspace tetherd ...` (uid `tether`, only
      `PROCMGR_AID_PATHSPACE` added). Check: `pidin -p tetherd` shows a non-zero uid; attach works; a run
      without the ability fails with a clear message naming the fix. Error semantics (spec 4.1): the client's
      own timeout or signal -> `EINTR`; Tether's deadline -> `ETIMEDOUT`; test both.
- [x] [QNX] Exporter: export allowlists, devctl allowlist, per-peer worker as mapped user, limits.
      Non-root listener: verify which abilities the fork-and-setuid step needs (`setuid`/`setgid` limited to
      the mapped uid range with `procmgr_ability` subranges) and run with only those; if it cannot work
      non-root, document why in DECISIONS.md and keep the M0.7 root-listener design.
- [x] [QNX] FIFO/blocking open (M0 lesson 5): an exported FIFO with no writer must not hold an exporter
      worker forever. Opens run on their own bounded thread, count toward `max_inflight_per_peer`, and a late
      handle is closed. Check: 20 such opens get `ETIMEDOUT` at the deadline while a normal read on the same
      peer still answers within 50 ms; after the writer appears nothing leaks.
- [x] [QNX] Unchanged tools work across nodes: `ls`, `cat`, `dd`, and the demo client.
- [x] [QNX] `examples/demo-sensor` resource manager and demo client.

## M4 Security

- [x] [QNX] TLS 1.3 mutual auth with pinned fingerprints; `tether keygen`.
- [x] [QNX] Negative tests: unknown certificate, forged peer name, denied path, denied devctl, root mapping,
      oversized message, request flood. All refused and logged.
- [x] [QNX] Audit log via slog2 and file; `tether audit --tail`.
- [x] [HOST] `docs/THREAT_MODEL.md` updated with links to each passing test.

## M5 Robustness and performance

- [x] [QNX] Heartbeats, down detection, reconnect with back-off, `/net/<node>/.status`.
      Fast recovery (M0 lesson 6: plain TCP took 3.1-20 s): on a missed-heartbeat verdict close the socket
      and reconnect at once (back-off 100 ms doubling to 2 s, reset on success), never wait for TCP
      retransmission. Check: down detected within 3 heartbeats + 100 ms; first successful request within 1 s
      after the link returns (10 runs, raw data committed).
- [x] [QNX] Failure tests: link cut, peer kill, tetherd restart on either side, 64 concurrent clients.
      Then replace the **Pending** parts of rows 2 and 4 in `docs/THREAT_MODEL.md` with links to the tests.
- [x] [QNX] M5.3 Priority across nodes, with a measured before/after.
- [x] [QNX] `make bench`: latency percentiles per operation, throughput, failure-detection time; raw data committed.

## M6 Product polish

- [x] [QNX] `tether` CLI: status, ls, ping, keygen, check-policy, audit.
- [x] [HOST] Optional host CLI or dashboard that reads `.status` over SSH (only if time allows).
- [x] [HOST] README: problem, quickstart on two QEMU nodes in under 15 minutes, evidence of QNX use, limits.
      (19 s measured with the nodes booted; the full from-scratch time is part of the M8 clean-checkout test.)
- [x] [HOST] `docs/EVIDENCE_MAP.md`: each QNX feature used -> file and function -> test -> evidence path.

## M7 Hardware and stretch

- [x] [HOST] aarch64 build (`-Vgcc_ntoaarch64le`) compiles cleanly; the wire format is checked for layout
      independence by unit tests (no running Pi: QEMU only, decided 2026-11-20).
- [-] [HUMAN] SKIPPED (QEMU only): Pi 5 with the QNX image and a real I2C device.
- [x] [QNX] M7.2 Stretch: security-policy confinement of tetherd (`config/secpol/tether.pol`, `docs/SECPOL.md`).
- [x] [QNX] M7.3 Stretch: remote readiness notifications (`select`/`ionotify`). Split from M7.2 on 2026-11-21;
      taken after M8 if time allows (a v1 non-goal in the spec).

## M8 Documentation and submission

- [x] [HOST] Codelab (bonus prize): "Write a forwarding resource manager on QNX 8.0", tested by `make docs-check`.
- [x] [HOST] `docs/DEVPOST.md` draft (under 600 words) built from verified facts and `docs/SOURCES.md`.
- [x] [HOST] `docs/DEMO_SCRIPT.md` updated to match what works, with exact commands.
- [x] [HOST] Clean-checkout test: follow the README from scratch; licence, secret and SDK-file scans.
- [x] [HOST] Demo video, produced unattended: record each scene of `docs/DEMO_SCRIPT.md` from real runs on
      the two QEMU nodes with asciinema (`pip install --user asciinema`; casts committed under `release/casts/`),
      render to MP4 (no host sudo: e.g. `agg` binary or a pyte+Pillow renderer, `ffmpeg` from
      `pip install --user imageio-ffmpeg` or a static build in `~/.local/bin`), burn in captions from the
      script's text, title cards as plain text frames, no music, no QNX logos, 1080p, total 2:45 (+/- 5 s).
      Output `release/tether-demo.mp4` (git-ignored: over the 5 MB push limit) plus `release/captions.srt` and
      `release/BUILD_VIDEO.md` with the exact commands. Check: `ffprobe` duration and resolution logged.
      If a tool cannot be installed without host sudo, record it in BLOCKERS.md.
- [ ] [HUMAN] Watch the video, upload it to YouTube, review all claims, make the repo public (13 Dec), submit
      on Devpost (14 Dec) using `docs/DEVPOST.md`.
