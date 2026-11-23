# Design decisions

Format: date, decision, reason, alternatives considered.

- 2026-11-19: Project **Tether**: a secure, user-space successor to Qnet for QNX 8.0. Chosen after community research
  showed Qnet's removal as an unaddressed gap; no public replacement found (searched 19 Nov 2026).
- 2026-11-19: Path-level proxy of resource-manager operations only; no arbitrary kernel-message forwarding.
  Reason: feasible in user space and avoids Qnet's kernel coupling.
- 2026-11-19: Explicit failure semantics with deadlines on every request, instead of Qnet's hidden blocking.
- 2026-11-19: TLS 1.3 with mutual authentication and pinned certificates; exporter decides permissions and
  maps each peer to an unprivileged local user. Reason: closes the class of bug behind CVE-2017-3891.
- 2026-11-19: No broadcast discovery; static peers.
- 2026-11-19: C17 for tetherd (native QNX APIs). Optional host tools in Python.
- 2026-11-19: Apache-2.0 licence.
- 2026-11-19: Planned category Robotics & Medical (multi-board robots); Automotive avoided because it overlaps the
  author's day job. Final choice at submission.
- 2026-11-20: Development host is Ubuntu in WSL2 with QNX SDP 8.0 and QEMU 10.1.2 (KVM). See docs/VERSIONS.md.
- Fallback if M0 is NO-GO: Knot, a message-passing hang and deadlock detector.
- 2026-11-20: M0.1: run the proxy as root only long enough to `resmgr_attach()`, then drop to an unprivileged uid
  (spike `-u`). Alternative `on -A nonroot,allow,pathspace` also works and is documented. Reason: no image
  rebuild; the human approved target sudo. Rejected: rebuilding the image with different options.
- 2026-11-20: M0.2 surprise (QNX 8.0): `readdir()` uses `_IO_READ` + `_IO_XTYPE_READDIR`, not `read()`; `/dev`
  is a client-side union of servers. Decision: the exporter lists directories with `opendir()`/`readdir()` and
  repacks plain `struct dirent` records. Alternative (forward the raw message to one fd) loses the union.
- 2026-11-20: M0.2 surprise (QNX 8.0): `_IO_STAT` reply status is the stat form (`_STAT_FORM_T64_2008`), not
  `EOK`. Decision: always reply with that status; tested by comparing `ls -l` output.
- 2026-11-20: M0.2: use the QNX 8.0 `combo` connect callout for `stat(path)` (deferred, no OCB) and answer
  `_IO_CONNECT_COMBINE` messages synchronously in the handler thread with the request deadline.
- 2026-11-20: M0.2: bind OCBs from the worker thread with a saved `ctp->id`/`ctp->info` (docs: those are the
  only fields `resmgr_open_bind()` uses), so opens are deferred like every other request.
- 2026-11-20: M0.2: lengths for write and devctl come from `ctp->info.srcmsglen`/`dstmsglen`, never from
  `nbytes`; devctl payload limit 16 KB enforced with `E2BIG`.
- 2026-11-20: M0.3: deadlines are enforced by the proxy (a reaper answers `ETIMEDOUT`), independent of the
  backend; the worker's own wait is bounded with `TimerTimeout()`. Reason: a busy local server may ignore
  unblock pulses (measured: direct access to the busy demo device took 3 s despite a 500 ms timeout).
- 2026-11-20: M0.3 limitation: `TimerTimeout()` covers only the first kernel call of `open()`. M3 decision
  pending: exporter opens with `O_NONBLOCK` where the device allows it, else a dedicated open thread.
- 2026-11-20: M0.4: node B is a second unpack of the quick-start tarball run directly with QEMU (own disk, MAC
  52:54:00:cf:bf:ee), IP from the libvirt lease file. Reason: no rebuild, no host sudo (approved by the human).
- 2026-11-20: M0.5: handles carry the connection generation; after a reconnect old handles fail with
  `ENOTCONN` (spec: never silently re-attach). Measured: plain TCP needs seconds to recover after a cut, so M5
  heartbeats must declare the link down and reconnect rather than wait for TCP retransmission.
- 2026-11-20: M0.6: OpenSSL as shipped (SDK headers 3.0.22, target runtime 3.6.3, soname 3); qcrypto not
  needed. Ed25519 node keys created on each node, peers pinned by SHA-256 certificate fingerprint plus validity
  dates. `tether keygen` will backdate `notBefore` (24 h) because the VMs run no NTP (measured 17 s skew).
  A link is up only after an authenticated HELLO reply (TLS 1.3 reports client-cert rejection at first read).
- 2026-11-20: M0.7: exporter = root listener that only accepts and forks; each peer's worker process calls
  `setgroups(0)`, `setgid`, `setuid` to the mapped user and verifies `setuid(0)` fails before serving.
- 2026-11-20: M0 result: **GO** (docs/M0_RESULT.md).
- 2026-11-20: Repository made **private** (`gh repo edit --visibility private`, requested by the human) and
  pushing allowed only through `scripts/prepush_check.sh` as a pre-push hook (no keys, no SDK/licence files, no
  ELF, no file over 5 MB, `make verify-host` must pass). The gate scans every blob in the pushed range, so a key
  committed and later deleted still blocks the push. Reason: unattended runs push, so the check must be
  automatic. The human makes the repo public on 13 Dec.
- 2026-11-20: Default `tetherd` start is non-root with only `PROCMGR_AID_PATHSPACE` added
  (`on -u tether -A nonroot,allow,pathspace`). Root-then-drop stays as the fallback. Reason: least privilege;
  both were measured to work in M0.1. Alternative rejected: running as root (Qnet's failure class).
- 2026-11-20: Client unblock (own `TimerTimeout` or signal) returns `EINTR`; Tether's deadline returns
  `ETIMEDOUT`. Reason: the server sees only an unblock request and cannot tell timer from signal; `EINTR` is
  the convention of `iofunc_unblock_default()` and what M0.3 measured. Alternative rejected: `ETIMEDOUT` for
  both, which would hide whether the client or Tether gave up.
- 2026-11-20: Node clocks synced from the host by `scripts/nodes_up.sh` before every unattended iteration
  (`sudo -n toybox date -u -s @<host epoch>`; B was 2 min ahead today). Reason: M0.6 first run failed on
  certificate validity because of skew. NTP not used: the test bridge has no NTP server.
- 2026-11-20: FIFO/blocking open handling moved into M3 (bounded open thread counted toward in-flight limits)
  and fast reconnect into M5 (reconnect at once on down verdict, target first success within 1 s).
- 2026-11-20: Raspberry Pi tasks skipped (QEMU only), requested by the human. The aarch64 build is kept as a
  compile-only check.
- 2026-11-20: The demo video is produced unattended from asciinema recordings of real runs, rendered to MP4
  with burned-in captions, no music. The MP4 is git-ignored (over the 5 MB push limit); casts, captions and
  build commands are committed. Only the upload stays with the human.
- 2026-11-20: `overnight.sh` now runs preflight (disk check, `scripts/nodes_up.sh`), the worker session, a
  separate reviewer session that re-runs verify-host/verify-qnx and checks every PROGRESS claim against
  evidence (writes `REVIEW.md`; failures become `[REVIEW]` tasks in PLAN.md), and pushes only when the worker
  succeeded and the verdict is PASS. The reviewer may change only REVIEW.md and PLAN.md; other changes are
  reverted. Reason: the human asked for zero manual work, so verification must not rely on the worker alone.
- 2026-11-20: Free disk 834 GB, so node B's 48 GB copy was kept as is (no thin copy needed). The disk check
  stops the run below 10 GB.
- 2026-11-20: M1 build layout: `make build` runs `mk/qnx.mk` through `scripts/with_qnx.sh` (loads the SDP
  environment if needed); output in `build/<arch>/`. Portable modules (no QNX headers) are listed in
  `mk/sources.mk` and also built on the host by `mk/host.mk` with `-std=c17 -Wpedantic -Wconversion` and
  ASan/UBSan for unit tests and fuzzing. QNX code uses `-std=gnu17` (C17 plus the GNU extensions some
  QNX headers need). Reason: one source of truth for what is portable; host tests catch UB early.
- 2026-11-20: `make verify-qnx` runs every `tests/qnx/<task-id>.sh` and writes `$EVIDENCE_ROOT/<task-id>/`
  (commands, output, uname of both nodes, date). Each test prints PASS/FAIL lines and exits with the failure
  count. It syncs both node clocks first: node B drifted 3 s within minutes of `nodes_up.sh` (found by the
  new doctor check). Reason: evidence tied to plan task ids, reproducible by the reviewer into logs/review/.
- 2026-11-20: Lint = shellcheck (pip `shellcheck-py`, no host sudo) at warning level, with SC2319 disabled in
  `.shellcheckrc` because the tests use `[ cond ]; check $?` deliberately. No clang/cppcheck on the host:
  the official LLVM 18.1.8 release tarball is unpacked into `~/.local/llvm18` for libFuzzer; without it
  verify-host still replays the committed corpus with gcc + sanitizers. The M0 spike is not linted (kept
  for the record).
- 2026-11-20: `make docs-check` checks backticked repository paths and `make` targets in user-facing docs;
  planning/history docs (PLAN, PROJECT_SPEC, CONTEST_CHECKLIST, DECISIONS) name future files and are skipped.
- 2026-11-20: Protocol v1 (docs/PROTOCOL.md): 20-byte big-endian header with a priority byte (for M5.3),
  one IO type with six ops instead of one type per op, and fixed wire values for errno, open flags and stat
  mode (QNX and Linux errno numbers differ). REPLY bodies depend on the request, so the client decodes them
  with the request type it remembers by id. The decoder rejects bad paths (`..`, `.`, `//`, NUL) itself,
  so the policy never sees them. Any framing error closes the connection. Alternatives rejected: raw
  structs (layout-dependent, the M0 spike's risk); a self-describing encoding such as CBOR (more parser
  surface to fuzz for no gain).
- 2026-11-20: Fuzzing uses the official LLVM release tarball in `~/.local` (no host sudo). LLVM 18.1.8
  needs `libtinfo.so.5`, which Ubuntu 24.04 lacks (symbol versions differ, so a symlink does not work);
  switched to LLVM 20.1.8 (`LLVM-20.1.8-Linux-X64.tar.xz`).
- 2026-11-20: Policy format extends the spec example: `identity` (cert/key paths), per-peer `address`
  (this node uses the peer, attaches /net/<peer>) and/or `map_user` (the peer uses this node), optional
  `priority: [min, max]`, `heartbeat`, `audit`. One file per node covers both roles. Own strict YAML-subset
  parser (no libyaml in the SDK target tree; a small parser is easier to fuzz). Unknown keys are errors so a
  typo cannot weaken a policy; `devctl` without `devctl_allow` is an error (deny by default); exporting `/`
  and mapping a peer to root/uid 0 are errors. Default `max_msg_bytes` is 65600, not 65536: a full 64 KiB
  write is 24 header bytes + 65536 data (spec example updated).
- 2026-11-20: Demo sensor devctl codes are written as numbers in a portable header
  (`examples/demo-sensor/demo_sensor.h`) so the policy can resolve `DCMD_DEMO_*` names on any host; the
  sensor checks them against the QNX `__DIOT/__DIOF/__DION` macros at compile time.
- 2026-11-20: TLS from the start in M3 (not plain TCP first): the M0.6 probe already proved TLS 1.3 on the
  targets, and retrofitting it later would rework the transport. M4 keeps the negative tests and audit.
- 2026-11-20: One I/O thread per link owns the SSL object (OpenSSL forbids concurrent use of one SSL);
  other threads queue frames (bounded send queue, wake pipe). Both sides send PING every interval and treat
  any frame as liveness. The proxy answers clients directly from the link thread (MsgReply/MsgError are
  non-blocking), so it needs no worker threads; the exporter runs each admitted request on its own thread.
- 2026-11-20: Exporter deadline: at the deadline the exporter replies ETIMEDOUT and interrupts the blocked
  call with SIGUSR2 (no SA_RESTART), repeated every 10 ms until it lets go; this also bounds `open()` of a
  FIFO, which TimerTimeout() cannot (M0 lesson 5). TimerTimeout() is still armed for read/write/devctl.
- 2026-11-20: Every request gets exactly one reply from the exporter (ECANCELED after a CANCEL). Found by the
  M3.1 leak check: without it the proxy kept cancelled jobs, and the OCBs they reference, until the 30 s
  backstop. With it a late open is closed by the exporter itself (it sees the request was answered).
- 2026-11-20: Client TimerTimeout() on open() cannot interrupt Tether: it bounds only open()'s first kernel
  call (path resolution by procnto); Tether's deadline answers instead (ETIMEDOUT at 2 s, measured). Signals
  do interrupt a held open (EINTR, 501 ms). Documented in the README limits.
- 2026-11-20: Ancestor folders of exports (/, /dev, /data) are synthetic on the exporter: they list only the
  next component of exports this peer may use, so `ls /net/<peer>/dev` shows what the peer may open and
  nothing else. Opening a device for write needs the `write` op even if only devctl is used (O_RDWR opens).
- 2026-11-20: Binaries are installed in /data/tether/bin (root-owned, 0755) because the daemon users cannot
  read /data/home/qnxuser. Users tether (900), tether_a (901), tether_b (902) and keys are created on the
  nodes by scripts/node_setup.sh; `tether keygen` runs on each node so private keys never leave it.
- 2026-11-20: M3.2 non-root exporter listener: `on -u tether -A nonroot,allow,setuid:901-902
  -A nonroot,allow,setgid:900-902 tetherd ...`. Measured on QNX 8.0: `on -u tether` leaves the supplementary
  group 900; `setgroups()` is refused unless the setgid subrange also covers the group being dropped (900),
  and an empty group list is checked against gid 0 (works only with setgid:0-902, rejected: it would let the
  daemon join group root). So the worker sets its groups to exactly its own gid and verifies afterwards that
  uid, gid and groups are the mapped ones and that setuid(0)/setgid(0) fail. Root-listener remains possible.
- 2026-11-21: **Correction.** Twelve PROGRESS.md lines (M1.1 to M3.5) had times typed by the worker, up to 1 h 31 min
  later than the commits that added them (for example M3.1 said 22:45, committed 21:39). They were rewritten to
  their commit times with `scripts/check_progress_times.sh --fix`. Rule from now on: times come only from
  `date` or git; the check is part of `make verify-host`, the pre-push gate and the review. A line earlier than
  its commit is allowed (evidence times, batch commits), a later one is not.
- 2026-11-21: The automatic "uncommitted worker changes" commit cf14899 (an unfinished M2.2 fuzz campaign
  with an unfixed policy crash, partial M4.1/M4.2 evidence with scratch files k, n, s, t, w, x) was moved
  off main to branch `wip/2026-11-20`; main was reset to ed50beb (both unpushed). Nothing was re-ticked.
  `overnight.sh` now puts leftovers on `wip/<date>` instead of main. Reason: main must hold only finished,
  verified work.
- 2026-11-21: Usage limits are not failures: `overnight.sh` parses the reset time from the limit message and
  sleeps until then plus 5 min (30 min if no time is given), then retries the same step. The run continues
  until DONE or 2026-12-14 12:00 Berlin; it stops on three consecutive real failures (non-zero exit that is
  not a limit and leaves no repository progress). The reviewer runs on Sonnet with fewer turns to save usage;
  the worker keeps the default model. Reason: on 2026-11-20 the run stopped after three limit errors in 30 min.
- 2026-11-21: **Policy fuzz finding (M2.2, input bf9122ba).** `ops: [.., devctl]` with `devctl_allow: []` was
  accepted: the validator only checked that the key was present. At run time nothing would have passed (the
  allowlist check denies every command), so it was not a hole, but it broke the validator's own rule and
  would silently confuse an operator. Fix: an empty `devctl_allow` list is an error with a fix hint. The
  input is kept as `fuzz/corpus/policy/regress-empty-devctl-allow-bf9122ba` (replayed by `make verify-host`),
  as the unit case `test_regress_empty_devctl_allow` and as fixture `29_empty_devctl_allow.yaml`.
  `scripts/fuzz_campaign.sh` now defaults to 1800 s for both fuzzers (the policy fuzzer had 600 s).
- 2026-11-21: M4.1: TLS 1.3 is checked from the outside with the target's own `openssl s_client` (TLS 1.2
  client gets alert 70, a client without a certificate is refused and audited, the pinned certificate is
  accepted), not only through tetherd. The client context pins only the configured peer, so a wrong server
  is refused inside the verify callback (X509_V_ERR_CERT_REJECTED); its message now says the fingerprint is
  not pinned and how to compare it (`tether fingerprint` on the peer). Reason: actionable errors.
- 2026-11-21: M4.2: **listener bounds.** The exporter forked one worker per TCP connection without a limit,
  so a host without a certificate could create unlimited handshake workers, and a valid peer could open
  several sessions and multiply `max_open_per_peer`, `max_inflight_per_peer` and `rate_per_s`. Fix: the
  listener keeps a control socketpair per worker; at most 8 workers may be unauthenticated at once (excess
  connections are closed at once, audited with a log line every 100), and after authentication a worker
  asks the listener for admission: one session per peer, a second gets an ERROR (EBUSY) and a lingering
  close (half-close + 500 ms drain, otherwise the unread HELLO turns the close into a TCP reset that
  discards the ERROR). Chosen over "the new session replaces the old one" because the non-root listener
  (uid tether) has no ability to signal workers running as the mapped users, and a stale session ends
  by itself after 3 missed heartbeats (600 ms).
- 2026-11-21: M4.2: the request-flood test runs the exporter with `rate_per_s: 500` and a pipelined
  malicious client (window 16, below `max_inflight_per_peer`), so only the rate limit can refuse. At the
  test policy's 5000/s a QEMU exporter serves about 4300 stat requests/s, so the limiter would hardly fire
  and the test would prove nothing. Measured (evidence/M4.2/output.txt): 5000 requests in 1.17 s, ok=1078 (500 burst + 500/s),
  EAGAIN=3922, every request answered.
- 2026-11-21: The unfinished M4.1/M4.2 work on `wip/2026-11-20` was reused file by file
  (`tests/tools/evil_peer.c`, `tests/qnx/M4.2.sh`, the build and deploy hunks); its test helper passed the
  arguments in the wrong order, which is why it never passed. Fixed and extended.
- 2026-11-21: M4.3: **slog2.** API checked in the SDK header `sys/slog2.h` (QNX 8.0): `slog2_register`,
  `slog2f`, `slog2_reset`, `SLOG2_LIMIT_RETRIES`. Each tetherd process registers buffer set `tetherd`
  with buffers `log` (4 pages) and `audit` (8 pages). A forked child (listener, per-connection worker)
  calls `slog2_reset()` and registers again, so each process writes its own buffer set; verified on QNX:
  the worker running as tether_a appears in `slog2info -b tetherd`. `slog2f(.., "%s", ..)` is used, not
  `slog2c`, because the header calls slog2c's argument "a constant string" and the messages are built at
  run time. `SLOG2_LIMIT_RETRIES` with 64 retries: logging must never wait without bound. The audit file
  stays the primary record (slog2 buffers are rings and are lost at reboot).
- 2026-11-21: M4.3: `tether audit` reads at most the last 1 MiB of the file (the first partial line is
  skipped), prints at most 500 records, and `--follow` polls every 200 ms and restarts from the top when
  the file shrinks. Reason: bounded memory and time on any file size; no inotify dependency.
- 2026-11-21: Observation (M4.3 evidence): `cat` and demo-client issue a generic devctl before reading;
  on an export without `devctl` in `ops` it is denied and audited like any other denial. Kept: deny by
  default and "every denial is logged" matter more than a quieter log.
- 2026-11-21: M4.4: threat-model row 5 ("packet capture shows no broadcast") is proven on QNX with the
  image's own `tcpdump` and `sockstat` (`tests/qnx/M4.4.sh`), because capturing on the WSL host bridge
  would need host sudo. `sockstat -4` without `-P` fails on the image ("cap_getprotobyname: divert"), so
  the test asks per protocol and requires the UDP list to contain mdnsd, so an empty list cannot pass.
  Row 6's coverage report is gcov on the host (`scripts/coverage.sh`, portable modules only; the
  resource-manager code is covered by the QNX tests). Rows 2 and 4 stay marked **Pending** until M5.
- 2026-11-21: M5.1: **link-cut method.** The cut is made on node A with pf (`pfctl`, on the image) so the
  cut, the verdict and the recovery are timed on one monotonic clock. Two pf pitfalls found and avoided:
  (1) dropping *outbound* packets makes the local send() fail with EPERM, so the link dropped at once on a
  socket error (detect ~200 ms) and the heartbeat was never tested; only inbound packets from B are
  dropped now, which A sees as silence like a cable cut. (2) With the default stateful `pass all`, a
  connection opened during the cut got a state entry, its SYN-ACK bypassed the block rule and the entry
  kept later cuts from working; the ruleset is stateless and states are flushed before each cut.
  `pfctl -f` exits 1 on this image (no /etc/pf.os) but loads the rules; the script does not rely on it.
- 2026-11-21: M5.1: TCP connect attempts get a quarter of the peer's deadline, 250..1000 ms (500 ms by
  default), instead of a fixed 1 s. Reason: a SYN lost during the outage held the attempt for 1 s after
  the link was back, and the request waiting on it failed. An idle link (no requests) follows the
  back-off alone and may take up to about 2.5 s to come back (measured 1101 ms in one 10 s cut); a
  request brings the next attempt forward, which is what the 1 s target is about. `.status` now shows
  `reconnect: backoff_ms=.. next_try_in_ms=..` and `last_outage_ms`.
- 2026-11-21: M5.2: **client-side request window.** With 64 concurrent clients the proxy forwarded every
  request and the exporter's `max_inflight_per_peer` answered the excess with EAGAIN, so unchanged
  programs saw "Resource temporarily unavailable" (measured: 32 of 64 blocking opens). The exporter limit
  stays (it is the defence against a hostile peer); the proxy now sends at most `max_inflight` per peer
  (client policy, 1-256, default 16) and parks the rest in FIFO order until a reply frees a slot or the
  deadline passes (ETIMEDOUT); a non-blocking open gets EAGAIN. Chosen over advertising the server's limit
  in the HELLO reply because it needs no wire change; the operator sets it at or below the exporter's
  limit (`docs/POLICY.md`). The test client policy keeps 64 so that M3.2 still exercises the exporter's
  own limit; M5.2 runs with 32 and shows both cases.
- 2026-11-21: M5.2: when A's tetherd dies, a client blocked in a remote read gets EBADF from the kernel at
  once (measured), and `/net/<peer>` disappears; a restarted proxy's first connection can be refused for
  a few ms while B's old session ends (one session per peer), then the next attempt is admitted.
- 2026-11-21: M5.3: **priority across nodes.** The proxy already sent the client thread's priority
  (`ctp->info.priority`) and B's job threads already ran at it, clamped to the export's `priority` range.
  Missing piece found while designing the measurement: B's link I/O thread (and the session's deadline
  reaper) ran at the default 10, so local load above 10 delayed every request before it reached its own
  thread. They now run at the highest `prio_max` among the exports this peer may use (`tlink_cfg.io_priority`;
  falls back to the inherited priority if not permitted, checked by a unit test). Measurement: two
  duty-cycle hogs (20 ms busy / 5 ms idle, priority 15, one per CPU of B), 200 open+read+close samples per
  case; "before" is the same code with the export at `[10, 10]`, i.e. no propagation at all (job and I/O
  threads at 10). Python helpers on the target keep every raw sample.
- 2026-11-21: M5.4: `make bench` uses a small C tool (`bench/tether_bench.c`, qcc) that times ordinary
  POSIX calls, so the numbers are what an unchanged program sees; the same calls run locally on B as the
  baseline. Raw samples are kept per case. The committed run is the one `make verify-qnx TESTS=M5.4`
  records (`evidence/M5.4/bench/`); `make bench` alone writes to `logs/bench` (not committed) so a casual
  run never overwrites evidence. `docs/BENCHMARKS.md` copies the numbers from that run.
- 2026-11-21: M6.1: `tether ls` finds exports by walking `/net/<node>` and treating folders with inode 0
  and mode 0555 as synthetic (documented contract in `docs/PROTOCOL.md`), instead of a new "list exports"
  message: no wire change, and it lists exactly what the exporter lets this peer reach. `tether ping`
  stats the first entry of the peer's root, because the proxy answers the mount point itself locally
  (measured: 0.06 ms vs 1.4-3.3 ms one level down).
- 2026-11-21: M6.4: `docs/EVIDENCE_MAP.md` is checked by a script (`scripts/check_evidence_map.py`, in
  `make docs-check`), not by hand: each row must name a file that defines the listed functions, a test
  paired with its own evidence folder, a folder with `uname` showing QNX 8.0.0, and an excerpt that occurs
  verbatim in that folder's `output.txt` (inside the `§N` section if one is named). Reason: the map is what
  judges and automated analysis read, so it must not drift from the code or quote output that never
  happened. Host-only proofs (fuzzing, coverage) are listed below the table, not in it.
- 2026-11-21: M7.1: layout independence is shown with hand-written golden bytes (from `docs/PROTOCOL.md`)
  encoded from junk-filled structs and decoded at start offsets 0..7, plus a static check that only the
  byte-wise cursors in `proto.c` touch wire bytes, plus a mutation check (host byte order in `wr_u32` makes
  21 checks fail). Reason: there is no aarch64 or big-endian target to run on, and the host has no 32-bit
  libraries (`gcc -m32` cannot link), so a second running ABI was not available; fixed constants make the
  result independent of the machine that runs it. The qcc x86_64 build of the same test runs on both QNX
  nodes; the qcc aarch64 build is compiled and linked only, and the docs say so.
- 2026-11-21: M7.2 security-policy confinement: a run-time pushed, mutable policy (`secpolpush`) on the
  existing quick-start images, not a rebuilt `--secpol=secure` image. Reason: the image already ships
  `secpolpush`, `libsecpol` and `on -T`, so no rebuild is needed and A and B stay as documented; a whole-system
  policy (every process typed) is a product-integration task outside Tether. Only Tether's types are
  confined; `allow_attach default /...;` and `allow_link default /...;` keep the untyped image working.
- 2026-11-21: M7.2 surprises on QNX 8.0 (checked against the local QNX 8.0 docs, recorded in docs/SECPOL.md):
  (1) with any policy active, untyped root needs rules to attach paths and create procmgr symlinks;
  (2) typed processes need the custom ability `network/jailroot` (io-sock) for `socket()`, found with
  `secpolmonitor` (not in the docs); (3) `allow default <t>:channel connect` does not let untyped processes
  connect, so the proxy relabels its channel `default` instead; (4) `secpol_get_type_name(NULL, id)` fails
  with EINVAL although the docs allow NULL, so `sec_type_name()` calls `secpol_open()` first; (5) typed root
  has no read override, so the policy file is 0444 in `/data/tether`, not in the 0700 `etc/`.
- 2026-11-21: M7.2: when `tetherd` runs with a type, refused attach and refused user switches name the
  security-policy rule to add (type looked up with `secpol_type_id()`), because the old hint (add the
  path-space ability) is wrong under a policy. The old hint pointed to a missing `docs/INSTALL.md`; both now
  point to `docs/SECPOL.md`.
- 2026-11-21: [REVIEW] M5.2 window check. Two causes. (1) The test started B's FIFO writer on a fixed 1.4 s
  timer, which raced with ssh and Python start-up on A (Python alone takes over 1.5 s on the QEMU nodes):
  late opens found the writer already there and never filled the window (0 or 28 waits). The writer is now
  triggered by state: A polls its own `.status` until 32 requests are sent and 32 wait, then the host opens
  the writer. (2) With the window full, B refused some requests with EAGAIN although A never had more than
  32 in flight: `job_finish()` sent the reply, wrote the audit record and only then released the slot, so
  A's next request could arrive first. The slot is now released before the reply, and a separate counter
  (`running`) keeps session teardown waiting until each job thread has also finished its reply and audit.
- 2026-11-21: M8.1 codelab is drift-proof instead of hand-maintained: code excerpts in `docs/CODELAB.md` must
  be whole lines of `examples/codelab/*.c`, and every command block with its expected output must equal the
  transcript of the last passing QNX run (`tests/qnx/M8.1.sh` runs the doc on node A). `make docs-check`
  checks both and builds the codelab code with qcc -Werror. Reason: the bonus judges a tutorial, and one
  wrong command costs more than the checker.
- 2026-11-21: M8.1 codelab code surprises on QNX 8.0: `sys/iofunc.h` must be included before
  `sys/dispatch.h`, otherwise `RESMGR_OCB_T`/`RESMGR_HANDLE_T` default to `void` and handler assignments fail
  with -Werror; `SETIOV()` takes a non-const pointer.
- 2026-11-21: [REVIEW] M5.2, third cause (found once the window filled reliably: 3 of 8 runs had one open
  answered ETIMEDOUT after about 480 ms, 2 of 8 earlier runs had 32 EBUSY). The exporter marked a job slot
  `used` and released the lock before setting its deadline, id and header; the 10 ms deadline reaper could see
  the zeroed deadline and cancel the job at once (and then keep signalling its thread). A new job is now
  invisible to the reaper (`deadline_ms = UINT64_MAX`, `replied = 1`) until it is fully set up. After the fix:
  10 of 10 repro runs clean. Ruled out on the way, each measured on B: the pipe manager alone (6 x 64 local
  opens as uid 901, all ok) and `TimerTimeout()` before `open()` (12 x 32, all ok).
- 2026-11-21: M8.1 measured on QNX 8.0: when a `TimerTimeout()` on `read()` of a FIFO expires, the kernel sends
  the pipe manager an unblock pulse and the pipe manager answers EINTR, not ETIMEDOUT. The codelab's reader
  thread therefore checks its own deadline and replies ETIMEDOUT, the same rule as Tether (spec 4: Tether's
  deadline -> ETIMEDOUT, the client's own unblock -> EINTR).
- 2026-11-21: M8.2 DEVPOST draft is checked by a script, like the codelab and the evidence map: every measured number must occur as a token in an `evidence/...` file named in the same paragraph, and every URL must be in `docs/SOURCES.md`. Reason: the Devpost text is what judges read first, so it must not quote a number that was never measured. Numbers are quoted exactly as recorded (4448 us, not 4.4 ms) so the check can find them. The category line stays a comment: the human chooses at submission.
- 2026-11-21: [REVIEW] M5.2 EBUSY, cause found (BLOCKERS.md entry closed). Measured on node B without Tether
  (`tests/tools/fifo_busy.c`, QNX 8.0.0): when blocked `open()`s of a FIFO are interrupted by a signal and new
  opens of the same FIFO arrive at the same moment, the pipe manager answers most new opens with EBUSY
  (interleaved, as Tether's deadline plus its request window do it: 29-31 of 32 in 5 of 5 rounds; all
  interrupted first, then 32 new: 0-2 of 32); released by a writer instead: 0 of 32. In M5.2 this happened
  whenever the host's FIFO writer (started over ssh, often over 1 s on QEMU) arrived after the 2 s deadline:
  B correctly interrupted the held opens and forwarded the pipe manager's EBUSY for the next ones. Fix in
  the test, not in Tether: section 1 runs with an 8 s deadline on both sides, so the writer always comes
  first (3 of 3 runs and the full suite pass). Tether keeps forwarding the device's own error unchanged:
  hiding or retrying it would change the exported device's semantics. A second contributor was found on
  the way: writers left blocked forever on old, unlinked FIFOs by the earlier timer-based test (6 on B,
  started 16:02-16:03); `scripts/node_setup.sh` now releases any opener of the old FIFO with an O_RDWR open
  (never blocks on QNX) before it recreates the FIFO, and warns if anything stays blocked on the pipe manager.
- 2026-11-21: M8.3 demo scenes are a script (`scripts/demo.sh N`) that prints each command as typed and runs it on the node, instead of hand-typed commands. Reason: the video task records it unattended, the QNX test checks the same scenes, and `make docs-check` compares the commands in docs/DEMO_SCRIPT.md with the recorded transcript, so the script, the doc and the footage cannot drift apart. Scene 6 shows committed evidence files rather than a new benchmark run, which would take minutes of footage.
- 2026-11-21: Every C, header, shell and Python file carries `SPDX-License-Identifier: Apache-2.0` (first line, or after the shebang). Reason: the contest requires a detectable open-source licence and judging may use automated analysis; per-file identifiers make the licence of each file unambiguous when files are copied out of the repository (the codelab invites that). The clean-checkout test (M8.4) checks it.
- 2026-11-21: M8.4 the clean-checkout test is a script run twice: warm (nodes up) and cold (both VMs powered off with tmux kill-session, as nodes_up.sh itself does when a node hangs). Reason: the README promised the from-scratch time for M8; a cold run is the honest number, and the warm one is what a developer sees day to day. The one-time setup (SDP install, image unpack, SSH key) is not timed: it depends on downloads and licence steps outside the repository.
- 2026-11-21: M8.5 demo video renderer is our own small script (`scripts/render_video.py`: pyte terminal emulation, Pillow frames, imageio-ffmpeg's ffmpeg) rather than `agg`. Reason: all three install with `pip --user` (no host sudo, no Rust toolchain), and the script reads the timeline and captions straight from docs/DEMO_SCRIPT.md so the video cannot drift from the script. Recordings play at real speed; each scene is paced with `DEMO_PAUSE` to fill its slot and the last frame is held; a recording longer than its slot is refused, never sped up. Frame headers say "real run on QNX 8.0" only for scenes with commands on a node; scene 6 (committed evidence printed on the host) is labelled as such.
- 2026-11-21: M7.3 remote readiness is a long-poll, not a forwarded event. The proxy's `io_notify` handler answers from the handle's remembered readiness and arms the client's event with `iofunc_notify()`; while anyone is armed, one POLL request per handle waits in `poll()` on B and ends shortly before the deadline (B keeps 1/10 of the budget, at most 100 ms, to reply), and the proxy asks again. Reasons: the QNX docs forbid `_RESMGR_NOREPLY` from an `io_notify` handler (one message can cover several fds of a `select()`), so the handler cannot wait for B; a long-poll needs no new message direction (B never sends unsolicited frames, which keeps the protocol request/reply and every request bounded by a deadline); and a lost link simply fails the POLL, which wakes the clients so their next call reports `ENOTCONN` instead of waiting forever (Qnet's "event delivery can't report failure", THREAT_MODEL row 4). Remembered readiness is cleared by the next read, write or devctl on the handle. Long-polls are capped at a quarter of the peer's `max_inflight` so armed handles cannot starve normal requests; POLL needs `read` (input) or `write` (output) in the export's `ops`, because readiness reveals as much as the operation it waits for. Added as op 7 of the IO message within protocol version 1: nothing had been released.
- 2026-11-22: Decided by the human: M3.2's window check uses a slow demo device instead of a FIFO; the FIFO
  `EBUSY` stays documented in a separate platform test (QNX pipe-manager behaviour, reproduced without Tether).
  M8.1's codelab command uses `2>&1` so the transcript order is deterministic.
- 2026-11-22: `overnight.sh` accepted a DONE created by the worker although that iteration's review said FAIL
  (2026-11-21 22:53). Now DONE counts only after a PASS review in the same iteration, the worker never creates
  DONE, and a final audit (PLAN "Final audit (before DONE)") runs in fresh auditor sessions first. The release
  MP4 (1.8 MB) is committed; the pre-push gate keeps the 5 MB limit.
- 2026-11-22: M8.1 codelab: the missing-file command is now `cat /fwd/missing.txt 2>&1` (human decision), and
  `examples/codelab/step3_client.c` prints elapsed time in whole tenths, cut rather than rounded. Reason: the
  first re-run after the `2>&1` fix showed `2.1 s` for a 2000 ms deadline that fired about 50 ms late on
  QEMU; with rounding the shown value depends on scheduling noise. Cut tenths are still exact ("2.0 s" = at
  least 2.0 and under 2.1 s) and the codelab says so. Alternative rejected: a tolerance in the docs checker,
  which would weaken the "output exactly as shown" rule for every block.
- 2026-11-22: M3.2's window check uses B's `/dev/spike_slow` (5 s per read): 40 handles are opened one after
  the other, then 40 reads start at once (`tt.py par-read`), so each request is one held read and the open
  path, where the FIFO's `EBUSY` came from, is out of the check. A new check requires the 8 refusals to
  arrive under 500 ms.
- 2026-11-22: the exporter no longer calls `close()`/`closedir()` under the session lock or on the link I/O
  thread; a per-session closer thread does it, and a handle counts toward `max_open_per_peer` until its close
  returns (so the queue, sized `EXP_MAX_HANDLES` = the policy maximum of 1024, can never overflow). Found by
  the slow-device check above: `spike_slow` serves one read at a time and cannot take unblock pulses while it
  sleeps, so A's CLOSE of a handle whose read had timed out blocked B's I/O thread in `close()` for seconds.
  B stopped answering heartbeats, A declared the link down, and B refused the reconnect while the old
  session hung on (`pidin` on B: reaper in MUTEX on the I/O thread, I/O thread SEND-blocked on `demo_dev`).
  This is Qnet's "replies block over the network" lesson inside Tether itself. Alternatives rejected:
  `TimerTimeout()` around `close()` (QNX does not document whether the connection is detached when the close
  message times out, so it could leak fds), and closing on the job threads (a CLOSE is not a job and must not
  use a request slot). Session teardown waits at most 5 s for queued closes, like for jobs.
- 2026-11-22: the FIFO `EBUSY` observation moved from `tests/qnx/M5.2.sh` §5 into `tests/qnx/fifo_ebusy.sh`
  (human decision). It runs only on request (`make verify-qnx TESTS=fifo_ebusy`) because it checks QNX, not
  Tether; its checks cover only the harness and the writer control case, and the `EBUSY` count is printed as
  "OBSERVED". `tests/tools/fifo_busy.c` now waits at most 3 s for its openers: in one round on B two openers
  stayed blocked in the pipe manager with a writer open, and the tool hung in `pthread_join()`.
- 2026-11-22 (AUDIT.1): the README paragraph "Then ... On node A:" had been reflowed in the M7.3 commit, so
  `scripts/clean_checkout.sh` (which finds the node-A block by a line starting "On node A:") ran no node-A
  command and the clean-checkout test failed 6 checks on the first cold run. Fixed in the README (the anchor
  starts its line again), and `make docs-check` now fails when either quickstart anchor has no sh block
  after it, so a reflow cannot silently skip the block again.
- 2026-11-22 (AUDIT.1): the README and Devpost claim "users call the loss a major one" cited
  https://news.ycombinator.com/item?id=42079460. Checked with the HN item and search APIs: it is a 2024
  licensing story and no comment in it mentions Qnet. Removed; the claim now quotes what a source does say
  (Matteo Golin: "I very much hope they bring it back at some point, since it was an incredibly powerful
  tool."), and the OpenQNX quote in docs/SOURCES.md is now verbatim.
- 2026-11-22 (AUDIT.1): after a cold boot, the deadline checks of M3.1 and M3.3 failed (`ETIMEDOUT` after
  1910-1960 ms on A for a 2000 ms deadline; the other 19 tests passed, `evidence/AUDIT.1/suite-clock-off/`).
  Measured cause: QNX's startup measures the TSC frequency at boot (`pidin syspage=qtime`, CPS) and this boot
  measured 3216.4 MHz on A and 3067.2 MHz on B for the host's 2894.6 MHz TSC, so A's clock ran at 0.900 and
  B's at 0.944 of real time (measured against the host's CLOCK_MONOTONIC_RAW over 33 s: 0.8998 and 0.9436).
  B keeps the 2 s budget on its own clock, about 1.91 s on A's. Mechanism: QEMU emulates the timer that QNX
  calibrates against on the host's CLOCK_MONOTONIC, and on this WSL host that clock is slewed to 0.91-0.94
  of CLOCK_MONOTONIC_RAW, varying (WSL then steps the wall clock forward by about 2.1 s every 32 s;
  `evidence/AUDIT.1/host-clock-drift.txt`), so each guest inherits the slew at its boot. Not a Tether defect
  (real crystals differ by parts per million), and the checks were not loosened. Instead
  `scripts/check_clock_rate.py` requires the two nodes' CPS to agree within 1 % (what cross-node deadlines
  depend on); `make doctor` and `make verify-qnx` refuse to go on otherwise, and `scripts/nodes_up.sh`
  reboots the node further from the host TSC (at most 4 times). The guests' speed against real time is
  reported, not checked: about 0.90-0.95 here, so QEMU times are guest times a few % slow, which is covered
  by the existing "QEMU, not representative" label and now stated in docs/BENCHMARKS.md. Alternative
  rejected: fixing the frequency in the image's startup options (an image rebuild, no longer the unmodified
  quick-start image every claim is about).
- 2026-11-22 (AUDIT.4): docs/LIMITATIONS.md said that with more armed handles than the long-poll cap
  (a quarter of the peer's `max_inflight`, 16 here) the rest "are polled in turn and may wake up to one
  deadline late". No test covered it, and the code did not do it: a POLL that ended with nothing ready made
  its handle eligible again at once, and the scan of the armed list always started at the head, so the same
  16 handles were re-polled forever and the ones armed first were never polled. New `tests/qnx/M7.3.sh` §7b
  (one `select()` on 24 FIFOs of B, data written after 3 s to the FIFO armed first): before the fix 16 POLLs
  in flight and `select()` ran into its 10 s timeout with nothing ready (`evidence/AUDIT.4/before-fix/`);
  fix: a handle moves to the end of the armed list when its POLL starts (`armed_to_tail_locked()` in
  `src/tetherd/proxy.c`), so scans reach the handles that waited longest first; after the fix the data was
  seen 2-5 ms after the write in 3 of 3 runs (`evidence/AUDIT.4/after-fix*/`, `evidence/M7.3/`).
  Test detail: QNX's `mkfifo -m 0666` created mode 0644, so the test uses `chmod` as `scripts/node_setup.sh` does.
- 2026-11-22 (AUDIT.1): rule for "reproduces" in docs/CLAIMS_AUDIT.md. A measured QEMU number taken from one
  run counts as reproduced when the re-run meets the claim's stated limit and its range overlaps the claimed
  one; it is corrected when a bound it states is broken. So the README's "first request after the link
  returns succeeds within 255-316 ms" and the Devpost's "within 316.3 ms" were corrected (re-runs reached
  342.6 ms in the benchmark and 397.9 ms in M5.1), and the detection range now covers all four recorded runs
  of 10 cuts (479.9-624.2 ms). Numbers attributed to one named evidence file (THREAT_MODEL, BENCHMARKS
  tables) stay, with the audit values added next to them.
- 2026-11-22 (AUDIT.2): the priority result is now quoted from 5 runs per mode under identical load,
  alternated P N N P P N N P P N (`tests/qnx/AUDIT.2.sh`, `evidence/AUDIT.2/`): priority-30 client p50
  median 4244 us (4159-4357) with propagation, 20009 us (14589-20153) without; p99 6822 us (6397-7181)
  against 22958 us (20776-23197). The single M5.3 run (4448 / 20408 us) lies inside that spread; README and
  Devpost now quote the medians. The demo's scene 6 still prints the M5.3 summary, which is true as shown.
  The Devpost's "Nothing hangs." was removed: a universal claim no test can show (and it kept the text
  under 600 words).
- 2026-11-22 (AUDIT.3): the M7.2 controls run untyped while the policy is loaded, which is not "policy off".
  `tests/qnx/AUDIT.3.sh` needs a node where no policy was pushed since boot (a pushed policy cannot be
  removed), so it checks that precondition and stops otherwise; it is run on request, not by the full
  suite (its name does not start with M), right after `scripts/nodes_up.sh` on rebooted nodes. The OFF
  runs start everything as root, the strongest case for the claim "even when started as root".
- 2026-11-22 (AUDIT.4, fresh session): the new `tests/qnx/M7.3.sh` §7c (stale "readable": B's local
  reader takes the data, A's read must end at the 2 s deadline) failed in the full run and again alone: the
  read ended after 4007-4009 ms with 4 requests instead of 1. Measured cause (B's audit file): B arms
  `TimerTimeout()` up to the request's deadline; when it fired, QNX's pipe manager honoured the unblock and
  answered `EINTR` (the M0.3 convention), B forwarded `EINTR`, it reached A before A's own reaper answered
  `ETIMEDOUT`, and Python's `os.read()` retries `EINTR` (PEP 475), so a second read waited a second
  deadline. A C client would have seen `EINTR`, which spec 4 reserves for the client's own unblock. Fix in
  `src/tetherd/exporter.c` `job_finish()`: an `EINTR` from the bounded call within 10 ms of the job's
  deadline (timer rounding up to 1 ms early, reaper period 10 ms) is reported as `ETIMEDOUT` and counted
  as a timeout. Client unblocks are unaffected (B learns of those by CANCEL, which answers first). After:
  §7c 2006 ms `ETIMEDOUT`, M7.3 22/22, M3.1 25/25, M3.3 7/7, M3.2 23/23 (`evidence/AUDIT.4/after-fix-7c/`).
- 2026-11-22 (AUDIT.1, session 3): a third, fresh session repeated the cold-boot re-run on the current
  code (`evidence/AUDIT.1/session3/`: quickstart 69 s 22/22, full suite 21/21, `make bench`). By the rule
  above two claims were corrected: 64 KiB read throughput (README "20.8 MiB/s", Devpost "20.8-21.7 MiB/s";
  re-run 19.1 MiB/s) now reads "19.1-21.7 MiB/s in three benchmark runs", and the Devpost's link-cut
  sentence now covers three benchmark runs (479.9-606.7 ms, within 345.5 ms). README: six recorded runs of
  10 cuts (all inside 479.9-624.2 ms / 397.9 ms), quickstart cold 67-69 s. The wip leftovers of the stopped
  audit session (docs/CLAIMS_AUDIT.md, docs/JUDGE_REVIEW.md, SOURCES/DEVPOST wording, AUDIT.1/AUDIT.4/AUDIT.6
  evidence) were taken file by file from `wip/2026-11-22`, not merged; the four source quotes were re-read
  on the live pages and are verbatim. main as committed had failed `make verify-host` because the Devpost
  cited `evidence/AUDIT.1/bench/summary.txt`, which was only on the wip branch; restored.
- 2026-11-22 (AUDIT.6): no re-render: no caption, cast, demo script or file shown in scene 6 changed since
  the render commit cc57bc6. `release/BUILD_VIDEO.md` said the MP4 is git-ignored; it is committed
  (1.8 MB, under the 5 MB gate), so the text was corrected (the M8.5 plan text keeps its original wording).
- 2026-11-22: Decided by the human: one more unattended round (PLAN "M9 Post-audit improvements"): the video
  rework (VIDEO.1-7) first, then a cross-architecture check on a QEMU aarch64 QNX node if SDP 8.0 allows it
  without new licences or host sudo (building that image in its own runtime folder is approved; otherwise
  record why in BLOCKERS.md and skip), pipelined reads kept only if every test passes (never read ahead on
  devices or stateful files), and a sourced use-case section in README and DEVPOST. AUDIT.1 and AUDIT.5-7
  re-opened so the claims audit, judge scores, video check and final cold-boot run are redone after M9.
- 2026-11-22 (VIDEO.1): the priority caption uses the AUDIT.2 medians over 5 runs with propagation:
  priority 30 4.2 ms vs priority 10 12.9 ms under the same load, and the unloaded priority-30 p50 5.1 ms
  (idle-P-p30). The committed data has the baseline and the loaded median is below it, so "keeps its latency"
  stays (the AUDIT.2 test checks "within 3 ms of its no-load p50"). Spoken as "at the median" (median of the
  per-run p50s; BUILD_VIDEO.md says so) rather than "p50", which a voice reads badly.
- 2026-11-22 (VIDEO.4): terminal scenes moved from `scripts/demo.sh <n>` to one short script per scene,
  `demo/NN-name.sh`, plus node-side helpers in `demo/node/` that do their own `sudo` (reading the policy and
  audit log, pf for the cut, SIGKILL/restart). On screen every command is short (at most 88 columns, checked
  by M8.3); the helpers are committed and listed in DEMO_SCRIPT.md, so nothing is hidden that a reader cannot
  check. B runs a separate demo policy (`demo/policy-b.yaml.in`, `/data/tether/etc/demo-policy.yaml`) without
  the spike_* test devices; the test policy is untouched and M8.3 restarts Tether with it at the end, so the
  later tests are not affected. The title lines ("=== ... ===") are gone; the terminal is 88x20 at 34 px.
- 2026-11-22 (VIDEO.2/3/5): slides and charts are drawn by `scripts/render_video.py` with Pillow (no
  matplotlib on the host, and Pillow gives exact control at 1080p). Charts parse committed evidence files and
  cross-check the priority medians against the test's own summary lines; the render stops if a source is
  missing or disagrees. Two series colours #3987e5 / #d95926 on #1a1a19, checked with the dataviz palette
  validator in dark mode (lightness, chroma, CVD separation 26.8, normal-vision 31.8, contrast >= 3:1: all
  pass); every value is also printed as text, so colour is never the only cue. The end card is a full frame
  without bars (the old card kept the caption bar).
- 2026-11-22 (VIDEO.6): voice-over with Piper (piper-tts 1.8.0) and the voice en_US-ljspeech-high (voices
  repository MIT, LJ Speech data public domain) installed in a user venv `~/.local/share/tether-tts` (Ubuntu's
  pip refuses `--user` installs under PEP 668; a venv needs no sudo). espeak-ng was not used: not installed,
  and Piper sounds far more natural. One clip per caption sentence; the caption of a sentence is burned in
  while it is spoken, so captions, SRT and voice cannot drift. The timeline was re-cut to fit the measured
  speech: 2:46 total (limit for this plan: under 2:55). `check_demo_script.py` now requires an end before 2:55.
- 2026-11-22 (VIDEO.2): the opening is 21 s, not "about 15 s": its four sentences (sketch, what Qnet did,
  removal with documented weaknesses, the consequence on QNX 8.0) take 20.4 s with Piper's measured speech.
  Dropping a sentence would lose either the source-backed weakness claim or the "why it matters" line that
  VIDEO.2 asks for; the total stays 2:46. The "why it matters" sentence states only what follows from the
  removal ("the compute board can no longer simply open the sensor board's devices"); an earlier draft
  ("each shared device needs its own network code") was dropped because no source in docs/SOURCES.md backs it.
- 2026-11-22 (VIDEO.7): `tether ls` printed a 95-character header that wrapped mid-word in the video's
  88-column terminal; shortened to "exports of <node> that this node may use (operations: see <node>'s
  policy):" (81 characters for qnxqemu-b). M8.3 now fails on any line over 88 columns.
- 2026-11-22 (VIDEO.1-7, next session): the VIDEO work above was left uncommitted by a session that hit a usage
  limit (branch `wip/2026-11-22`). Restored selectively: code, docs, casts and the VIDEO.* evidence only. The
  evidence of other tasks on that branch (a full `make verify-qnx` run had overwritten `evidence/M*`, including
  the M5.4 benchmark that the DEVPOST and the charts cite) was not taken. Nothing was ticked on the old run's
  word: M6.1 and M8.3 re-run on QNX, every scene re-recorded, the voice regenerated from an empty cache, the
  video re-rendered and every contact sheet viewed again in this session.
- 2026-11-22 (VIDEO.6): regenerating the voice from an empty cache gave 138.6 s instead of 137.5 s and the
  opening no longer fitted its 21 s slot: Piper adds random noise to phoneme durations (`noise_w`). Set to 0
  (`NOISE_W` in `scripts/video_timeline.py`, part of the clip cache key): measured, 3 syntheses of one sentence
  gave 75776/75008/74496 samples with the voice's default and 75520 three times with 0; two full generations
  now give 137.3 s each. Alternative considered: wider slots, rejected because the clip lengths would still
  drift between runs. The ad-hoc fit check is now a committed script, `scripts/video_fit.py`.
- 2026-11-22 (M9.1): skipped. No aarch64 QEMU image can be built without new downloads: the SDP has no
  `startup-qemu-virt` (or any aarch64 startup program), and the Software Center package that provides it
  needs a myQNX login (`Request requires authorization`). Not installed into `~/qnx800` in any case (outside
  the sandbox: only the repo and QEMU runtime folders). Cross-architecture correctness stays covered by the
  M7.1 clean aarch64 build and the wire-layout tests (hand-written golden bytes, run on host and on QNX x86_64);
  BLOCKERS.md says what the human can do to re-open it. The partial build in `~/qnx800/images/qemu-arm`
  (about 260 MB) is kept so a later session can resume.
- 2026-11-22 (M9.2): pipelined reads as read-ahead with a new positional IO op, PREAD (op 8), instead of
  several plain READs in flight. The exporter runs each request on its own thread, so plain READs of one
  handle in flight together would race on the fd position. PREAD names its offset (`pread()`), the proxy keeps
  the position of such handles itself (lseek SET/CUR answered locally, END asks the exporter for the size).
  Safety: the exporter tells the proxy in the OPEN reply's status (bit 1; bit 0 was already "stateless")
  whether the opened object is a regular file, and refuses PREAD with ESPIPE on anything else, so a device
  is never read ahead even when the proxy is wrong. Stricter than the plan allowed: `reopen: stateless`
  exports that are devices (the demo sensor) are not read ahead either, because every read of such a device
  produces new data. Only handles opened read-only are positional, so there is no write/read ordering to
  keep. Read-ahead starts after the first read that filled the client's buffer, keeps at most 4 x 64 KiB
  per handle and 16 MiB in all, uses at most half of the peer's window and never parks in it. Kept data is
  used only when it covers the whole request (or reaches the end of the file), so a regular file never gives
  a short read before its end; reads over 64 KiB keep the existing 64 KiB cap. `tetherd -R` turns it off
  (the before/after runs use the same binary). Alternatives: splitting one large read into parallel
  requests (no gain for the common 4-64 KiB reads), a protocol version bump (nothing released yet).
- 2026-11-22 ([REVIEW] M5.3): the failing "before" check was not noise around one value but a bimodal load.
  The two CPU hogs on B (20 ms busy / 5 ms idle, one per CPU) started with a random relative phase: when
  their idle windows overlapped, priority-10 work on B waited for the common 5 ms window (p50 about 19-20 ms);
  when they did not, one CPU was free 10 ms of every 25 (p50 about 7 ms). Measured: with a median of 3
  rounds alone, 2 of 3 runs still failed (rounds of 7.0-7.5 ms and 18.5-20.2 ms in the same run,
  `logs/m53rep1-3`, not committed). Fix: `hog.py ... aligned` starts every cycle at a multiple of the period
  on B's monotonic clock, so both CPUs are idle in the same window; M5.3 also measures each loaded mode in 3
  rounds and checks the median p50. Thresholds unchanged (2x). After the fix 4 of 4 runs passed with every
  round of the no-propagation mode at 19.2-19.5 ms and the propagation mode at 4.4-4.9 ms
  (`evidence/M5.3/`). Alternative rejected: lowering the margin, which would hide the phase dependence.
  Consequence for the committed AUDIT.2 data (unaligned hogs): its priority-30 results are inside the
  aligned values, but its priority-10-with-propagation median (12944 us, spread 9788-20090) depends on the
  hogs' phase; `tests/qnx/AUDIT.2.sh` was left unchanged (Final audit section, audit sessions only).
- 2026-11-23 (AUDIT.1 session 4, after M9): the read-ahead throughput claim was re-measured after a cold
  boot with the same script and order (`scripts/bench_readahead.sh`, 5+5 alternated runs,
  `evidence/AUDIT.1/session4/readahead/stats.txt`). 4 KiB reads: 2.4 -> 41.7 MiB/s (spread 40.8-42.3,
  overlapping the first set's 40.7-42.1). 64 KiB reads with read-ahead: median 42.3, spread 41.5-42.3, which
  does not overlap the first set's 40.6-41.4. Under the audit rule (a single set's figure is reproduced only
  when the ranges overlap) the README and DEVPOST now quote both sets: "2.4 to 41.7-41.9 MiB/s" and
  "20.2-20.7 to 41.1-42.3 MiB/s", citing both evidence folders; BENCHMARKS has the second set. No test or
  threshold changed. Every other claim of README, DEVPOST, DEMO_SCRIPT, CODELAB and the captions reproduced
  (docs/CLAIMS_AUDIT.md, "S4:"), so the video is unchanged. The CLAIMS_AUDIT line numbers were stale after
  M9.3 added the use case; they were renumbered.
- 2026-11-23 (AUDIT.1 session 4): the previous session asked the audit whether the video caption "a
  low-priority one 12.9 ms" (AUDIT.2 median of priority 10 with propagation, recorded with unaligned CPU
  hogs) needs a re-run of `tests/qnx/AUDIT.2.sh` with aligned hogs and a re-render. Decision: keep it, no
  re-render. Reasons: the caption names its source (`evidence/AUDIT.2/output.txt`, cited in
  release/BUILD_VIDEO.md) and quotes it exactly; this session's aligned M5.3 value (19231 us) lies inside
  AUDIT.2's spread for that case (9788-20090 us); the claim the caption makes, that the high-priority read
  is much faster than the low-priority one under the same load, holds and is stronger with aligned load
  (4424 against 19231 us); and the AUDIT.2 figures quoted in README and DEVPOST (priority 30: 4244 against
  20009 us) reproduced (4424 and 19301 us). Re-running AUDIT.2 would replace a reproduced dataset to move
  one caption number that is already inside its stated spread.
