# Plan and acceptance checks

Tags: **[HOST]** verifiable on the WSL host. **[QNX]** must be built with qcc and run on a QNX 8.0 target with
evidence. **[HUMAN]** only the human can do it. Tick only after the check passed and is logged in `PROGRESS.md`.

Calendar (Berlin time): M0 by 22 Nov (GO/NO-GO). M1-M3 by 28 Nov. M4-M5 by 3 Dec. M6-M7 by 7 Dec.
M8 by 10 Dec (feature freeze). Release candidate 12 Dec. Submit 14 Dec. Deadline 15 Dec 20:00.
If behind: drop M7 stretch items first, then the priority feature (M5.3), then the Pi 5 demo (keep QEMU).

## M0 Feasibility spike (gate) — see `spike/SPIKE.md`

- [ ] [QNX] M0.1 Root or abilities: find how to run a resource manager on the target (it needs the path-space
      ability). Check `mkqnximage` options for root access or sudo; if a rebuild of the image is needed, do it in
      a copy of the runtime folder. Record the method in `docs/VERSIONS.md`.
- [ ] [QNX] M0.2 Local proxy: `spike/loopback_proxy.c` attaches `/net/local` with the directory flag and forwards
      open/read/write/devctl/close to the local path using a worker thread and deferred replies.
      Check: `ls /net/local/dev`, `head -c 16 /net/local/dev/zero | od`, a devctl round-trip on a demo device.
- [ ] [QNX] M0.3 Unblock: a client with `TimerTimeout` or a signal while a request is held returns cleanly, and the
      proxy does not hang or leak. Also check combined messages (for example `stat` after open).
- [ ] [QNX] M0.4 Second node: start a second QEMU instance (separate runtime folder, own disk) on the same bridge;
      both nodes reach each other over TCP. Record the commands in `docs/VERSIONS.md`.
- [ ] [QNX] M0.5 Remote proxy over plain TCP: node A reads `/net/b/dev/...` served by a small exporter on node B.
      Pull the link (stop B's network or the VM): client gets an error within the deadline. Measure round-trip time.
- [ ] [QNX] M0.6 TLS: `openssl version` on the target and in the SDK; a TLS 1.3 mutual-auth handshake between
      A and B using the SDK's OpenSSL. If not possible, try qcrypto; document.
- [ ] [QNX] M0.7 Credentials: a worker process on B switches to an unprivileged user and its device permissions apply.
- [ ] [HOST] M0.8 Write `docs/M0_RESULT.md`: GO or NO-GO with evidence for each item.
      GO needs M0.2, M0.3, M0.5. If M0.6 or M0.7 fail, GO with a documented fallback.
      NO-GO: stop, write the reasons and the alternative (Knot: message-passing hang detector) in BLOCKERS.md.

## M1 Foundations

- [ ] [HOST] Repo scaffold: LICENSE (Apache-2.0), NOTICE, .gitignore (SDK files, keys, build output), Makefile.
- [ ] [HOST] `make doctor`: SDK env, qcc, QEMU, targets reachable, free disk space, with fix hints.
- [ ] [QNX] `make build` and `make verify-qnx` deploy over SSH (IP from `mkqnximage --getip`) and store evidence.
- [ ] [HOST] Create PROGRESS, BLOCKERS, DECISIONS, SOURCES, LIMITATIONS, PROTOCOL docs.

## M2 Protocol and policy

- [ ] [HOST] Protocol encoder/decoder with strict bounds; unit tests; `docs/PROTOCOL.md`.
- [ ] [HOST] Fuzz the decoder on the host for at least 30 minutes; fix every finding; commit the corpus and result.
- [ ] [HOST] Policy parser and validator (`tether check-policy`) with actionable errors; 20 invalid fixtures.

## M3 Core proxy and exporter

- [ ] [QNX] Proxy: directory attach per peer, all v1 operations, combined messages, deferred replies, deadlines.
- [ ] [QNX] Exporter: export allowlists, devctl allowlist, per-peer worker as mapped user, limits.
- [ ] [QNX] Unchanged tools work across nodes: `ls`, `cat`, `dd`, and the demo client.
- [ ] [QNX] `examples/demo-sensor` resource manager and demo client.

## M4 Security

- [ ] [QNX] TLS 1.3 mutual auth with pinned fingerprints; `tether keygen`.
- [ ] [QNX] Negative tests: unknown certificate, forged peer name, denied path, denied devctl, root mapping,
      oversized message, request flood. All refused and logged.
- [ ] [QNX] Audit log via slog2 and file; `tether audit --tail`.
- [ ] [HOST] `docs/THREAT_MODEL.md` updated with links to each passing test.

## M5 Robustness and performance

- [ ] [QNX] Heartbeats, down detection, reconnect with back-off, `/net/<node>/.status`.
- [ ] [QNX] Failure tests: link cut, peer kill, tetherd restart on either side, 64 concurrent clients.
- [ ] [QNX] M5.3 Priority across nodes, with a measured before/after.
- [ ] [QNX] `make bench`: latency percentiles per operation, throughput, failure-detection time; raw data committed.

## M6 Product polish

- [ ] [QNX] `tether` CLI: status, ls, ping, keygen, check-policy, audit.
- [ ] [HOST] Optional host CLI or dashboard that reads `.status` over SSH (only if time allows).
- [ ] [HOST] README: problem, quickstart on two QEMU nodes in under 15 minutes, evidence of QNX use, limits.
- [ ] [HOST] `docs/EVIDENCE_MAP.md`: each QNX feature used -> file and function -> test -> evidence path.

## M7 Hardware and stretch

- [ ] [QNX] aarch64 build for Raspberry Pi 5 (`-Vgcc_ntoaarch64le`); check struct layout across x86_64 and aarch64.
- [ ] [HUMAN] Pi 5 with the QNX image; a real I2C device read from the QEMU node or a second Pi. Save evidence.
- [ ] [QNX] Stretch: security-policy confinement of tetherd; remote readiness notifications (`select`).

## M8 Documentation and submission

- [ ] [HOST] Codelab (bonus prize): "Write a forwarding resource manager on QNX 8.0", tested by `make docs-check`.
- [ ] [HOST] `docs/DEVPOST.md` draft (under 600 words) built from verified facts and `docs/SOURCES.md`.
- [ ] [HOST] `docs/DEMO_SCRIPT.md` updated to match what works, with exact commands.
- [ ] [HOST] Clean-checkout test: follow the README from scratch; licence, secret and SDK-file scans.
- [ ] [HUMAN] Record the video, upload to YouTube, review all claims, make the repo public, submit on Devpost.
