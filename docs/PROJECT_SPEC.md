# Tether: specification

## 1. Problem

QNX 8.0 discontinued Qnet, which let a program on one QNX node use another node's devices and services through
the normal path space (`/net/<node>/...`) with no code changes. QNX lists no replacement. Multi-board systems
are increasingly common (zonal vehicle architectures, robots with several compute boards, a main board plus
sensor nodes), and teams now write custom networking code for each device they need to share.
Qnet itself had serious, documented weaknesses (see `docs/THREAT_MODEL.md`), which are the likely reasons it was removed.

Impact case for the README and Devpost text: every claim needs a URL in `docs/SOURCES.md`. Use the QNX 8.0
discontinuation notice, the community statements about the loss, and the Qnet security research.
Do not claim QNX's reasons for the removal as fact: QNX did not publish them. Say "documented weaknesses".

## 2. One-sentence pitch

Qnet's idea, done safely: unchanged QNX 8.0 programs open `/net/<node>/dev/...`, over authenticated, encrypted
links where the exporting node decides every permission, with failures that are explicit and bounded.

## 3. Architecture

```
NODE A (client side)                                   NODE B (exporting side)
app (unchanged)                                        tetherd exporter
  | open/read/write/devctl/close on /net/b/dev/x         | policy check (path, operation, peer)
  v                                                      | worker process per peer, running as the
tetherd proxy: resource manager attached at /net/<node>  | mapped unprivileged local user
  | deferred replies, per-request deadline               | performs the real call on /dev/x
  | unblock handling (client timeouts and signals)       v
  +---- TLS 1.3, mutual authentication, framed protocol ---- local device or resource manager
```

One `tetherd` binary per node, with two roles that can be enabled independently: proxy and exporter.
Pure user space. No kernel changes, no network-stack modules, ordinary sockets.

## 4. Proxy (client side)

- `resmgr_attach()` with the directory flag at `/net/<node>` for every configured peer; the handler receives the
  remainder path. Needs the path-space ability (`PROCMGR_AID_PATHSPACE`), measured in M0.1.
- Default start is **non-root with only the path-space ability added**:
  `on -u tether -A nonroot,allow,pathspace tetherd ...` (run by root, for example from the boot script or
  `sudo`). An unprivileged caller cannot grant itself the ability, so `tetherd` refuses to start without it and
  says how to fix it. Starting as root and dropping privileges after the attach is the documented fallback.
- Supported operations (v1): open, close, read, write, lseek, devctl, stat, readdir (reading a directory),
  plus correct handling of combined messages, and readiness (`select`/`poll`/`ionotify`, M7.3, as a
  long-poll). Everything else returns `ENOSYS` with a clear log line.
- Every request gets a deadline (per-export, default 2 s). On expiry the client gets `ETIMEDOUT`.
- Error semantics for a held request (decided after M0.3):
  - Tether's own deadline expired -> `ETIMEDOUT`.
  - The client unblocked itself (its own `TimerTimeout()` or a signal) -> `EINTR`. The server only sees an
    unblock request and cannot tell a timer from a signal; `EINTR` is the QNX convention of
    `iofunc_unblock_default()` and what M0.3 measured. Documented in `docs/PROTOCOL.md` and the README.
  - Link lost -> `ENOTCONN` on existing handles; peer unreachable at open -> `EHOSTDOWN`.
- Replies are deferred (`_RESMGR_NOREPLY` then `MsgReply`/`MsgError`), so one slow remote never blocks others.
- Client unblocks (signals, `TimerTimeout`) are honoured using the documented unblock handler and the
  `_NTO_MI_UNBLOCK_REQ` check, then the remote request is cancelled.
- Non-blocking opens get `EAGAIN` instead of waiting.
- Lengths always come from the real message sizes, never from the `devctl` size hint. devctl payload limit 16 KB.
- File descriptors on a lost link fail with `ENOTCONN` until closed; after reconnect they stay failed unless the
  export is marked `reopen: stateless`. Never silently re-attach a stateful device.

## 5. Exporter (server side)

- Explicit export list in `/etc/tether/policy.yaml`. Nothing is exported unless listed. Example:
  ```yaml
  node: pi-b
  listen: 0.0.0.0:7755
  peers:
    pi-a: { cert_fingerprint: "sha256:...", map_user: tether_pi_a }
  exports:
    - path: /dev/i2c1
      ops: [open, read, write, devctl]
      devctl_allow: [DCMD_I2C_SEND, DCMD_I2C_RECV, DCMD_I2C_SENDRECV]
      peers: [pi-a]
      timeout_ms: 500
      reopen: stateless
    - path: /dev/ser1
      ops: [open, read, write]
      peers: [pi-a]
  limits: { max_open_per_peer: 32, max_inflight_per_peer: 16, max_msg_bytes: 65600, rate_per_s: 2000 }
  ```
- The peer identity comes from the authenticated certificate, never from a user ID the peer claims.
- Each peer is served by a worker process running as its mapped unprivileged local user, so the normal local
  permission checks of the exported device apply. Root is never forwarded.
- Optional (stretch): confine `tetherd` with a QNX security policy; verify availability first.
- Every request is checked against the export's operation and devctl allowlists before it touches the device.
- `open()` can block in the exported server (a FIFO without a writer), and `TimerTimeout()` only bounds path
  resolution (M0 lesson 5). Each open therefore runs on its own bounded thread that counts toward
  `max_inflight_per_peer`; the client gets `ETIMEDOUT` at the deadline and a late handle is closed at once.
- Audit log (slog2 plus a file): time, peer, path, operation, result, duration. Denials are always logged.

## 6. Transport and protocol

- TLS 1.3 with mutual certificate authentication (OpenSSL shipped with QNX 8.0; check version and TLS support
  in M0). Certificates pinned per peer by fingerprint. A `tether keygen` command creates node keys.
- Framed binary protocol, versioned: header (version, type, request id, length, deadline), then payload.
  Message types: HELLO, OPEN, IO (read/write/lseek/stat/readdir), DEVCTL, CLOSE, CANCEL, REPLY, ERROR, PING, PONG.
  Strict length checks; unknown types rejected; documented in `docs/PROTOCOL.md`.
- Heartbeat PING every 200 ms by default; a peer is declared down after 3 missed heartbeats. Failure-detection
  time is measured and published.
- Reconnect with exponential back-off. Link status at `/net/<node>/.status` (readable text: state, RTT, errors).
  Fast recovery: plain TCP took 3.1 s to 20 s to recover after a cut in M0.5, so on a down verdict the socket is
  closed and a new connection is tried at once (back-off 100 ms doubling to 2 s, reset on success). Target:
  first successful request within 1 s after the link returns (measured in M5).
- Clocks: certificate validity needs roughly synced clocks. `tether keygen` backdates `notBefore` by 24 h; the
  QEMU test nodes have no NTP, so `scripts/nodes_up.sh` sets both clocks from the host at boot.
- No broadcast discovery. Peers are configured statically.

## 7. Priority across nodes (QNX-specific extra)

QNX propagates the client's priority to a local server. Tether carries the client thread's priority in the
request and the exporter's worker serves it at that priority, clamped to a configured range per export.
Measure it: a high-priority remote read keeps its latency while low-priority remote load runs. Verify the APIs
(thread priority of the sender from `MsgInfo`, setting a worker thread's priority) before building.

## 8. CLI (on the target)

`tether status` (peers, state, RTT), `tether ls <node>` (exports visible to this node), `tether ping <node>`,
`tether keygen`, `tether check-policy <file>`, `tether audit --tail`.

## 9. Demo devices and tools

Use what works on QEMU first: a small demo resource manager `examples/demo-sensor` that serves `/dev/demo_sensor`
(read returns a simulated reading; devctl sets the rate and returns statistics), an unchanged client tool, and
standard utilities (`cat`, `ls`, `dd`). QEMU only: the Raspberry Pi 5 demo is skipped (decided 2026-11-20).

## 10. Testing

- Unit tests for the protocol, policy parser, deadline logic.
- Protocol fuzzing on the host (libFuzzer or AFL++ against the decoder) and a malicious-peer test client.
- Two-node integration tests on QEMU: unchanged tools, policy denials, forged identity, link cut, reconnect,
  client timeouts and signals, many concurrent clients, large reads, combined messages.
- Benchmarks: round-trip latency per operation (p50/p99/p99.9/max), throughput, failure-detection time,
  priority test. Raw data committed; QEMU numbers labelled.

## 11. Non-goals

No mmap or shared memory across nodes, no interrupts, no forwarding of arbitrary kernel messages, no
remote `ionotify`/`select` in v1 (stretch; done in M7.3 as a long-poll, limits in `docs/LIMITATIONS.md`), no real-time guarantees over the network, no certification claims.
