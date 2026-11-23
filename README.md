# Tether

**Qnet's idea, done safely, for QNX 8.0.** Unchanged programs on one QNX node open
`/net/<node>/dev/...` and use the devices and services of another node, over authenticated, encrypted
links where the exporting node decides every permission, with failures that are explicit and bounded.

Built for and tested on **QNX SDP 8.0** (QNX 8.0.0 kernel), compiled with **qcc 12.2.0**
(`-Vgcc_ntox86_64`), run on **two QEMU x86_64 nodes** booted from the QNX 8.0 quick-start image.
No real hardware was used. Every measured number in this repository comes from those QEMU nodes, so treat
it as "QEMU, not representative".

## Why

QNX 8.0 removed Qnet together with the io-pkt network stack
([discontinuation notice](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/networking.html)).
With Qnet, a program could use another node's resource managers through the normal path space with no code
changes. QNX lists no replacement, and users miss it: one hopes QNX brings back "an incredibly powerful tool" ([sources](docs/SOURCES.md)). QNX did
not publish its reasons, but Qnet had documented weaknesses: no authentication beyond a user ID the sender
claims (CVE-2017-3891), broadcast discovery, coupling to the kernel and network stack, and blocking,
unbounded failures. Tether keeps the idea and answers each weakness. The answers are in
[docs/THREAT_MODEL.md](docs/THREAT_MODEL.md), and each one links to its test. It works on QNX in particular
because drivers and services there are user-space resource managers in one path space, so a proxy that is
itself a resource manager can stand in for any of them without kernel changes.

## What it does

- **Unchanged programs.** `cat`, `ls -l`, `dd`, `od`, `find`, `python3` and an ordinary devctl client work
  on `/net/<node>/...` (`tests/qnx/M3.4.sh`). Supported: open, close, read, write, lseek, stat, readdir and
  devctl, including combined messages.
- **Pure user space.** `tetherd` is a QNX resource manager. It attaches `/net/<node>` with
  `resmgr_attach(_RESMGR_FLAG_DIR)` and uses deferred replies, so one slow remote never blocks the others.
  It honours client unblocks (`_NTO_MI_UNBLOCK_REQ`). There are no kernel changes and no network-stack
  modules, only ordinary sockets.
- **Least privilege.** The proxy runs as uid `tether` with only `PROCMGR_AID_PATHSPACE` added. The exporter
  listener has only `setuid`/`setgid` for the mapped users. Each peer is served by a worker process running
  as its mapped unprivileged user, so the exporting node's own permission checks apply. Root is never
  forwarded.
- **Kernel-enforced second fence (optional).** With the QNX security policy `config/secpol/tether.pol`,
  `tetherd` runs with its own security type: the proxy may attach only its peers' `/net/<node>` paths
  and the exporter may switch only to the mapped uids and cannot reach typed local services, even when
  started as root or when `policy.yaml` is wrong ([docs/SECPOL.md](docs/SECPOL.md)).
- **Authenticated and encrypted.** TLS 1.3 only, with mutual authentication and pinned SHA-256
  certificate fingerprints, using OpenSSL as shipped with QNX 8.0. Identity comes from the certificate,
  never from a name the peer claims.
- **Deny by default.** An explicit export list, per-export operation and devctl allowlists, and per-peer
  limits on open handles, requests in flight, message size and rate. At most 8 pending handshakes and one
  session per peer. Every request is audited to a file and to **slog2**.
- **Explicit, bounded failures.** Every request has a deadline (`ETIMEDOUT`). A client's own
  `TimerTimeout()` or a signal gives `EINTR`. An unreachable peer gives `EHOSTDOWN`, and a stale handle
  gives `ENOTCONN`. A `reopen: stateless` export reopens itself after a reconnect. Heartbeats detect a
  silent link cut in 479.9-624.2 ms, and the first request after the link returns succeeds within 397.9 ms
  (80 silent cuts in eight recorded runs; limits 700 ms and 1 s; [benchmarks](docs/BENCHMARKS.md)).
- **Priority across nodes.** The client thread's QNX priority travels with the request, and the exporter
  serves the request at that priority, clamped per export. With CPU load on the exporting node, a
  priority-30 remote read had a median p50 of 4.2 ms (runs 4.2-4.4) with propagation and 20.0 ms
  (14.6-20.2) without it, p99 6.8 ms against 23.0 ms (5 alternated runs per mode, `evidence/AUDIT.2/`).
- **Read-ahead for files.** A regular file opened read-only is read with positional requests, up to
  4 x 64 KiB ahead of the reader; devices, FIFOs and other servers never are, so no device data is taken
  early (`tests/qnx/M9.2.sh`). Remote file reads went from 2.4 to 41.7-41.9 MiB/s with 4 KiB reads on QEMU
  (medians of two sets of 5 alternated runs; [benchmarks](docs/BENCHMARKS.md)).
- **Operable.** `tether status | ls | ping | keygen | fingerprint | check-policy | audit` on the node
  ([docs/CLI.md](docs/CLI.md)), plus `/net/<node>/.status` and a host dashboard
  (`tools/host/tether_dash.py`).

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

## Use case: a robot with a compute board and a sensor board

An illustrative example (names, addresses and paths are invented). A robot has two QNX 8.0 boards on
one Ethernet link. The **sensor board** runs the IMU driver, a resource manager at `/dev/demo_sensor`
(the demo sensor stands in for it here), and keeps calibration files in `/data/calib`. The
**compute board** runs perception and planning and needs both. With Qnet it would have opened
`/net/sensor/dev/...`; QNX 8.0 removed Qnet
([discontinuation notice](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/networking.html)),
so on QNX 8.0 the compute board can no longer simply open the sensor board's devices.

The sensor board decides what the compute board may do, `config/usecase/sensor-board.yaml`:

```yaml
# Use case (README.md, "Use case"): the sensor board of a robot. Invented names and paths; the demo
# sensor stands in for the IMU driver's resource manager. Validated by tether check-policy (make verify-host).
node: sensor
listen: 0.0.0.0:7755
identity: { cert: /etc/tether/node.crt, key: /etc/tether/node.key }
peers:
  compute: { cert_fingerprint: "sha256:00000000000000000000000000000000000000000000000000000000000000c1", map_user: tether_compute }
exports:
  - path: /dev/demo_sensor              # the IMU driver: read samples, set the rate, never calibrate remotely
    ops: [open, read, devctl, stat]
    devctl_allow: [DCMD_DEMO_GET_STATS, DCMD_DEMO_SET_RATE]
    peers: [compute]
    timeout_ms: 200
    reopen: stateless
    priority: [10, 40]
  - path: /data/calib                   # calibration files: read-only for the compute board
    ops: [open, read, lseek, stat, readdir]
    peers: [compute]
limits: { max_open_per_peer: 32, max_inflight_per_peer: 16, max_msg_bytes: 65600, rate_per_s: 2000 }
audit: { file: /var/log/tether-audit.log }
```

The compute board only names its peer, `config/usecase/compute-board.yaml`:

```yaml
# Use case (README.md, "Use case"): the compute board of a robot. Invented names and addresses.
# Validated by tether check-policy (make verify-host).
node: compute
identity: { cert: /etc/tether/node.crt, key: /etc/tether/node.key }
peers:
  sensor:
    address: 10.0.0.2:7755
    cert_fingerprint: "sha256:00000000000000000000000000000000000000000000000000000000000000c2"
    timeout_ms: 500
```

Then, on the compute board, unchanged programs use the sensor board:

```sh
tether status                                          # the link to "sensor": up, with its RTT
demo-client /net/sensor/dev/demo_sensor read           # a reading from the driver on the sensor board
demo-client /net/sensor/dev/demo_sensor rate 100       # an allowed devctl
demo-client /net/sensor/dev/demo_sensor calibrate 5    # refused (EACCES) and audited: not in devctl_allow
cp /net/sensor/data/calib/imu.yaml /tmp/               # a read-only calibration file (read ahead)
```

What the policy buys, and the test behind each point: the compute board's requests run on the sensor
board as the unprivileged user `tether_compute` (`tests/qnx/M3.2.sh`); calibration and writes to
`/data/calib` are refused and logged (`tests/qnx/M4.2.sh`, `tests/qnx/M4.3.sh`); a sensor read that takes
longer than 200 ms fails with `ETIMEDOUT` instead of stalling the planner (`tests/qnx/M3.1.sh`); a cut cable is
reported within about 0.6 s and the driver handle reopens itself after the link returns, because the export
is `reopen: stateless` (`tests/qnx/M5.1.sh`, `tests/qnx/M5.2.sh`); the planner's thread priority is
carried to the sensor board, within 10-40 (`tests/qnx/M5.3.sh`). Both files pass
`tether check-policy` in every `make verify-host`, and `make docs-check` checks that the two blocks above
are exactly those files.

## Quickstart (two QEMU nodes)

One-time prerequisites, done once per machine (described in [docs/VERSIONS.md](docs/VERSIONS.md)):

- QNX SDP 8.0 in `~/qnx800` with a free non-commercial licence; QEMU with KVM.
- The QNX 8.0 QEMU quick-start image unpacked twice: `~/qnx800/images/qemu/qemu` (node A) and
  `~/qnx800/images/qemu-b/qemu` (node B), plus an SSH key `~/.ssh/qnx_qemu_ed25519` installed for `qnxuser`.

Then, from this repository:

```sh
scripts/nodes_up.sh          # boot whichever node is down, wait for SSH, sync clocks, name node B
make doctor                  # SDK, qcc, QEMU, both nodes, clocks, disk; prints a fix for each problem
make build                   # qcc for x86_64 (make build ARCH=aarch64: compile check, not run)
scripts/deploy.sh            # copy the binaries to both nodes over SSH
scripts/node_setup.sh        # users, keys made on each node (tether keygen), policies, demo data
scripts/tether_up.sh start   # demo devices and tetherd on both nodes, non-root; waits for the link
ssh -i ~/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=~/.ssh/known_hosts_qnxqemu qnxuser@$(cat logs/ip_a)
```

From a fresh clone these steps took 23-24 s with both nodes running and 67-69 s with both VMs powered off
(boot included), in runs of `scripts/clean_checkout.sh` (`evidence/M8.4/`, `evidence/AUDIT.1/`). The
one-time prerequisites above are not included.

On node A:

```sh
cat /net/qnxqemu-b/data/share/hello.txt                       # a file that exists only on B
/data/tether/bin/tether status                                # link state, RTT, errors
/data/tether/bin/tether ls qnxqemu-b                          # what B lets this node use
/data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor read
/data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5   # refused by B's policy
```

Run every two-node test with `make verify-qnx` (evidence goes to `evidence/<task>/`) and the benchmarks
with `make bench`. Stop everything with `scripts/tether_up.sh stop`.

## Evidence of QNX use

Each feature is tested on QNX 8.0 by a script in `tests/qnx/`. Its last recorded run, with `uname -a` from
both nodes, is in `evidence/<task>/`. The full map, with the function that uses each feature and the
output line that proves it, is [docs/EVIDENCE_MAP.md](docs/EVIDENCE_MAP.md) (32 rows, checked by
`make docs-check`).

| QNX technology | Where | Proof |
|---|---|---|
| Resource manager, directory attach, deferred replies, combined messages | `src/tetherd/proxy.c` | `tests/qnx/M3.1.sh`, `evidence/M3.1/` |
| Client unblock (`_NTO_MI_UNBLOCK_REQ`), `EINTR` vs `ETIMEDOUT` | `src/tetherd/proxy.c` | `evidence/M3.1/`, `evidence/M3.3/` |
| Abilities granted at start with `on -A`: `PROCMGR_AID_PATHSPACE` only, setuid/setgid limited to the mapped uids | `tests/qnx/lib.sh` (start commands), `src/tetherd/proxy.c` (attach), `src/tetherd/exporter.c` (`drop_to`) | `evidence/M3.1/`, `evidence/M3.2/` |
| devctl forwarding with allowlists | `src/tetherd/exporter.c`, `examples/demo-sensor/` | `evidence/M3.2/`, `evidence/M3.5/` |
| Priority inheritance across nodes | `src/tetherd/exporter.c`, `src/tetherd/link.c` | `evidence/M5.3/` |
| `io_notify` with `iofunc_notify*()`: unchanged `select()`, `poll()`, `ionotify()` on another node's device | `src/tetherd/proxy.c` (`io_notify`), `src/tetherd/exporter.c` (`exec_poll`) | `tests/qnx/M7.3.sh`, `evidence/M7.3/` |
| Security policies: `on -T` types, `allow_attach`, channel connect rules, ability subranges, `secpolpush`, `secpol_type_id()` | `config/secpol/tether.pol`, `src/tetherd/log.c` (`sec_type_name`) | `tests/qnx/M7.2.sh`, `evidence/M7.2/` |
| slog2 logging and audit | `src/tetherd/log.c` | `evidence/M4.3/` |
| OpenSSL 3 from the SDK, TLS 1.3 mutual auth | `src/tetherd/tls.c` | `evidence/M4.1/`, `evidence/M4.2/` |
| Image tools: `pidin`, `sockstat`, `tcpdump`, `pfctl`, `slog2info` | `tests/qnx/` | `evidence/M4.4/`, `evidence/M5.1/` |

## Limits (by design)

No mmap or shared memory across nodes, no interrupts, no forwarding of arbitrary kernel messages, no
real-time guarantee over the network, and no certification claims. Remote `select`/`poll`/`ionotify` work
as a long-poll with documented limits.
Regular files opened read-only are read ahead (up to 4 x 64 KiB); devices never are. On QEMU this raised
reads of a remote file from 2.4 to 41.7-41.9 MiB/s with 4 KiB reads and from 20.2-20.7 to 41.1-42.3 MiB/s with
64 KiB reads (medians of 5 alternated runs in each of two sets, `evidence/M9.2-bench/`,
`evidence/AUDIT.1/session4/readahead/`; `tetherd -R` turns it off). A single read
returns at most 64 KiB. Details are in [docs/LIMITATIONS.md](docs/LIMITATIONS.md) and
[docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## Codelab

[Write a forwarding resource manager on QNX 8.0](docs/CODELAB.md): three small programs, from a one-file
resource manager to deferred replies with a deadline and client unblocks. Every command and output in it
comes from a real QNX 8.0 run (`tests/qnx/M8.1.sh`), and `make docs-check` keeps the page, the code in
`examples/codelab/` and that run in sync.

## More

[Specification](docs/PROJECT_SPEC.md) · [Protocol](docs/PROTOCOL.md) · [Policy format](docs/POLICY.md) ·
[Threat model](docs/THREAT_MODEL.md) · [Benchmarks](docs/BENCHMARKS.md) · [CLI](docs/CLI.md) ·
[Design decisions](docs/DECISIONS.md) · [Sources](docs/SOURCES.md)

Layout: `src/tetherd/` (daemon: proxy, exporter, protocol, TLS, policy), `src/tether/` (CLI),
`examples/demo-sensor/` (demo resource manager and client), `tests/` (unit, host, QNX), `fuzz/`, `bench/`,
`tools/host/`, `spike/` (M0 prototype, kept for the record), `evidence/`.

Licence: Apache-2.0 ([LICENSE](LICENSE), [NOTICE](NOTICE)). Not affiliated with or endorsed by QNX or
BlackBerry.
