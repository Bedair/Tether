# Evidence map: each QNX feature, where it is used, how it is proven

Each row links a QNX 8.0 feature to the file and function that use it, the test that exercises it on the
two QEMU nodes, the evidence folder of the last recorded run, and a line copied verbatim from that run's
`output.txt`. All rows are QNX-verified: built with `qcc` and run on QNX 8.0 (each evidence folder holds
`commands.txt`, `output.txt`, `date.txt` and `uname -a` of both targets). Timing numbers are from QEMU and
are not representative of hardware.

The table is checked mechanically by `scripts/check_evidence_map.py` (part of `make docs-check`; its own
test is `tests/host/test_evidence_map.sh` in `make verify-host`): every file exists and defines every
function named after it, every test script exists and matches its evidence folder, every folder shows
QNX 8.0.0, and every excerpt occurs in that folder's `output.txt`. Re-run a row's test with
`make verify-qnx TESTS=<id>` (for example `make verify-qnx TESTS=M3.1 EVIDENCE_ROOT=logs/try`).

<!-- map:begin -->
| # | QNX feature | Code | Test | Evidence | Excerpt |
|---|---|---|---|---|---|
| 1 | Resource manager attached at `/net/<node>` with `resmgr_attach()` and `_RESMGR_FLAG_DIR`; the handler receives the remainder path | `src/tetherd/proxy.c` `proxy_start()` `connect_open()` `build_path()` | `tests/qnx/M3.1.sh` §2 | `evidence/M3.1/` | `PASS: ls /net/qnxqemu-b shows only folders that lead to exports` |
| 2 | Path-space ability (`PROCMGR_AID_PATHSPACE`) granted with `on -A nonroot,allow,pathspace`; non-root start, clear refusal without it | `src/tetherd/proxy.c` `proxy_start()` `src/tetherd/main.c` `main()` | `tests/qnx/M3.1.sh` §1 | `evidence/M3.1/` | `PASS: without the ability tetherd exits 1 and names the fix` |
| 3 | Deferred replies: handlers return `_RESMGR_NOREPLY`, the answer comes later with `MsgReply()`, `MsgReplyv()` or `MsgError()`, so one slow remote never blocks other clients | `src/tetherd/proxy.c` `submit_io()` `io_read()` `reply_deferred_locked()` | `tests/qnx/M3.1.sh` §4 | `evidence/M3.1/` | `PASS: 20 concurrent cat clients all get the data` |
| 4 | Client unblock (its own `TimerTimeout()` or a signal): unblock callouts, `MsgInfo()` with the `_NTO_MI_UNBLOCK_REQ` race check, `iofunc_unblock_default()`, then the remote request is cancelled | `src/tetherd/proxy.c` `handle_unblock()` `io_unblock()` `connect_unblock()` `send_cancel_locked()` | `tests/qnx/M3.1.sh` §3 | `evidence/M3.1/` | `PASS: client TimerTimeout(500 ms) on a held read -> EINTR (501 ms)` |
| 5 | Per-request deadline on held receive-blocked clients: `ETIMEDOUT` via `MsgError()` at the deadline | `src/tetherd/proxy.c` `reaper_main()` `job_wait_sync()` | `tests/qnx/M3.1.sh` §3 | `evidence/M3.1/` | `PASS: held read (device takes 5 s) -> ETIMEDOUT at Tether's 2 s deadline (2005 ms)` |
| 6 | Combined messages: the connect combine callout (`_IO_CONNECT_COMBINE`, open+stat in one message) and `_IO_COMBINE_FLAG` on I/O messages | `src/tetherd/proxy.c` `connect_combo()` `is_combined()` | `tests/qnx/M3.1.sh` §2 | `evidence/M3.1/` | `PASS: ls -l (combined open+stat) is identical to B's` |
| 7 | Message lengths from the real message, read with `resmgr_msgget()`, never from the devctl size hint; devctl forwarding | `src/tetherd/proxy.c` `io_write()` `io_devctl()` | `tests/qnx/M3.1.sh` §2 | `evidence/M3.1/` | `PASS: devctl round trip (DIOTF) across nodes` |
| 8 | Dispatch layer and resource-manager thread pool (`dispatch_create()`, `thread_pool_create()` with `dispatch_unblock`) serving many clients at once | `src/tetherd/proxy.c` `proxy_run()` | `tests/qnx/M5.2.sh` §1 | `evidence/M5.2/` | `PASS: 64 threads open+read at the same time: all 64 succeed` |
| 9 | A complete demo resource manager (`iofunc_attr_init()`, `iofunc_read_verify()`, `iofunc_devctl_default()`, custom `DCMD_*` devctls) | `examples/demo-sensor/demo_sensor.c` `main()` `io_read()` `io_devctl()` | `tests/qnx/M3.5.sh` | `evidence/M3.5/` | `PASS: demo-sensor serves /dev/demo_sensor on B` |
| 10 | Unchanged QNX programs (`ls`, `cat`, `dd`, `find`, `python3`) use a device on another node through the path space | `src/tetherd/proxy.c` `connect_open()` `io_read()` `src/tetherd/exporter.c` `exec_io()` | `tests/qnx/M3.4.sh` | `evidence/M3.4/` | `PASS: dd bs=65536 reads the whole file` |
| 11 | Exporter calls `devctl()` on the real device only for allowlisted commands | `src/tetherd/exporter.c` `exec_devctl()` `admit()` | `tests/qnx/M3.2.sh` §4 | `evidence/M3.2/` | `PASS: DCMD_DEMO_CALIBRATE (not in devctl_allow) is refused` |
| 12 | Abilities with subranges: non-root listener started with only `setuid:901-902` and `setgid:900-902`; one worker process per peer drops to the mapped user | `src/tetherd/exporter.c` `drop_to()` `worker()` `admit_session()` | `tests/qnx/M3.2.sh` §1 | `evidence/M3.2/` | `PASS: exporter listener runs as uid 900 (tether), started with only setuid:901-902 and setgid:900-902` |
| 13 | Kernel timeouts: `TimerTimeout()` bounds each blocking call of an exporter job; a held `open()` (FIFO) is interrupted at the deadline | `src/tetherd/exporter.c` `arm_timeout()` `job_main()` `cancel_job()` | `tests/qnx/M3.3.sh` | `evidence/M3.3/` | `PASS: all 20 held opens get ETIMEDOUT at the 2 s deadline` |
| 14 | Per-peer limits: open handles, requests in flight, request rate | `src/tetherd/exporter.c` `handle_new()` `admit()` `rate_ok()` | `tests/qnx/M4.2.sh` §5 | `evidence/M4.2/` | `PASS: a flood of 5000 requests is limited and every request is answered: ok=1078, EAGAIN=3922` |
| 15 | TLS 1.3 with mutual authentication using the OpenSSL shipped with QNX 8.0; certificates pinned by SHA-256 fingerprint | `src/tetherd/tls.c` `tls_ctx_new()` `verify_pinned()` `tls_handshake()` | `tests/qnx/M4.1.sh` §2-3 | `evidence/M4.1/` | `PASS: a TLS 1.2 client gets a protocol-version alert` |
| 16 | Node keys made on the target: `tether keygen` (Ed25519, mode 0600, backdated `notBefore`) | `src/tetherd/tls.c` `tls_keygen()` `x509_fp()` `src/tether/keygen.c` `cmd_keygen()` | `tests/qnx/M4.1.sh` §1 | `evidence/M4.1/` | `PASS: tether's fingerprint equals openssl x509 -fingerprint -sha256` |
| 17 | Identity from the authenticated certificate, never from a claimed name or user ID | `src/tetherd/exporter.c` `admit()` `worker()` | `tests/qnx/M4.2.sh` §3 | `evidence/M4.2/` | `PASS: ...but served as peer qnxqemu-a: the claimed name is only logged` |
| 18 | System logging with `slog2` (`slog2_register()`, a buffer set per process, re-registered after `fork()`); denials at WARNING | `src/tetherd/log.c` `slog_open()` `log_after_fork()` `tlog()` `audit()` | `tests/qnx/M4.3.sh` | `evidence/M4.3/` | `PASS: denials are in B's slog2 audit buffer at WARNING` |
| 19 | Audit file and `tether audit` on the target | `src/tether/audit.c` `cmd_audit()` | `tests/qnx/M4.3.sh` | `evidence/M4.3/` | `PASS: tether audit --denied prints exactly the 3 denials of the file` |
| 20 | Heartbeats over the link and a bounded down verdict | `src/tetherd/link.c` `io_main()` `handle_frame()` | `tests/qnx/M5.1.sh` | `evidence/M5.1/` | `PASS: down verdict within 3 heartbeats + 100 ms (700 ms) in every run (0 over)` |
| 21 | Reconnect at once after a down verdict, then back-off 100 ms doubling to 2 s | `src/tetherd/proxy.c` `on_down()` `connector_main()` `connect_once()` | `tests/qnx/M5.1.sh` | `evidence/M5.1/` | `PASS: back-off after the down verdict: 100 ms doubling to 2 s (then 2 s)` |
| 22 | Link status as a readable file in the path space: `/net/<node>/.status` | `src/tetherd/proxy.c` `open_status()` `status_text()` | `tests/qnx/M5.1.sh` | `evidence/M5.1/` | `PASS: status shows the back-off reset after success and the last outage's length` |
| 23 | Stale handles: `ENOTCONN` after a link loss for stateful exports, transparent reopen only for `reopen: stateless` | `src/tetherd/proxy.c` `ocb_valid()` | `tests/qnx/M5.2.sh` §2 | `evidence/M5.2/` | `PASS: stateful handle: ok, then ENOTCONN, and it stays failed after the reconnect` |
| 24 | Microkernel design: Tether is an ordinary user-space process; killing it on B leaves every other process running | `src/tetherd/exporter.c` `exporter_run()` `src/tetherd/main.c` `main()` | `tests/qnx/M5.2.sh` §3 | `evidence/M5.2/` | `PASS: no other process on B was affected (same pids)` |
| 25 | Real-time priority across nodes: the client's priority from the receive info (`ctp->info.priority`) travels in the request; B serves it at that priority (`pthread_setschedparam()`), clamped per export | `src/tetherd/proxy.c` `connect_open()` `submit_io()` `src/tetherd/exporter.c` `admit()` `serve()` `src/tetherd/link.c` `tlink_start()` | `tests/qnx/M5.3.sh` | `evidence/M5.3/` | `PASS: after: under load the priority-30 client is more than 2x faster than priority 10 (p50 4448 vs 9968 us)` |
| 26 | Ordinary unicast TCP sockets to configured peers only; no broadcast discovery | `src/tetherd/proxy.c` `tcp_connect()` `src/tetherd/exporter.c` `exporter_run()` | `tests/qnx/M4.4.sh` | `evidence/M4.4/` | `PASS: none of them is broadcast or multicast, none is UDP` |
| 27 | Benchmark tool built with `qcc` and run on both nodes: latency per operation, throughput, failure detection | `bench/tether_bench.c` `lat()` `thru()` `one()` | `tests/qnx/M5.4.sh` | `evidence/M5.4/` | `PASS: 8 operations measured over /net and locally, no errors` |
| 28 | `tether` CLI on the target: status, ls, ping over the path space | `src/tether/net.c` `cmd_status()` `cmd_ls()` `cmd_ping()` | `tests/qnx/M6.1.sh` | `evidence/M6.1/` | `PASS: tether ls lists every export of B's policy and nothing else` |
<!-- map:end -->

Not in the table because they are host-only checks: protocol fuzzing (`evidence/M2.2/`), unit tests and
line coverage (`evidence/M4.4-coverage/`), and the policy parser host test (`evidence/M2.3-host/`).
The threat-model view of the same evidence is in `docs/THREAT_MODEL.md`.
