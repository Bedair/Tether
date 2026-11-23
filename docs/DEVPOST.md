# Tether: Qnet's idea, done safely, for QNX 8.0

<!-- Devpost draft, checked by make docs-check (scripts/check_devpost.py): under 600 words, URLs in
docs/SOURCES.md, numbers quoted from the named evidence. Category (human's choice): Robotics & Medical. -->

## Inspiration

QNX 8.0 removed Qnet with the io-pkt network stack
([discontinuation notice](https://www.qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/networking.html)).
With Qnet, programs used another node's resource managers through the normal path space. Users want it back
([blog](https://linguini1.github.io/blog/2025/06/03/qnet.html)). Qnet also had documented weaknesses: it trusted the user ID the sender claimed
([CVE-2017-3891](https://samvartaka.github.io/exploitation/2017/12/08/qnx-qnet)), discovered nodes by
broadcast, lived inside the kernel and network stack, and connecting to a dead node succeeded.

## What it does

Unchanged programs on node A open `/net/<node>/...` and use node B's devices and services as if local. Supported: open, read, write, lseek, stat,
readdir, devctl and combined messages.

- **Authenticated and encrypted:** TLS 1.3 only, mutual authentication, pinned certificate fingerprints.
  Identity comes from the certificate, never from a claimed name or user ID.
- **The exporter decides:** nothing is exported unless listed. Each export has operation and devctl
  allowlists, and each peer is served by a worker running as its mapped unprivileged user. Root is never
  forwarded. Every request is audited to a file and to slog2.
- **Bounded, explicit failures:** every request has a deadline (`ETIMEDOUT`). A client's own timeout or
  signal gives `EINTR`, a dead peer gives `EHOSTDOWN` and a stale handle gives `ENOTCONN`.
- **No broadcast:** peers are configured statically.
- **Read-ahead for files**, never for devices.

Example (invented names): a robot's compute board reads its sensor board's IMU driver and calibration
files at `/net/sensor/...`. The sensor board allows reads and a rate devctl, not calibration, and the
driver handle reopens itself after a cable fault. The README shows both policies.

## How we built it

`tetherd` is a QNX resource manager in C17, built with qcc 12.2.0 from QNX SDP 8.0. It attaches
`/net/<node>` with `resmgr_attach(_RESMGR_FLAG_DIR)`, replies late (`_RESMGR_NOREPLY`), honours client
unblocks (`_NTO_MI_UNBLOCK_REQ`) and runs non-root with only the path-space ability. A QNX security policy
can confine it further, even as root. QNX's priority model crosses the wire: the client thread's priority travels
with each request and the exporter serves it at that priority.

## Measured on two QEMU nodes (not representative)

Under CPU load on B, over 5 alternated runs each, a priority-30 remote request had a median p50 of
4244 us with propagation and 20009 us without it (`evidence/AUDIT.2/stats.txt`).

In three benchmark runs of 10 silent link cuts, a cut was detected in 479.9-606.7 ms, the first request
after the link returned succeeded within 345.5 ms (`evidence/M5.4/bench/summary.txt`,
`evidence/AUDIT.1/bench/summary.txt`, `evidence/AUDIT.1/session3/bench/summary.txt`).

Read-ahead raised remote file reads in 4 KiB blocks from 2.4 to 41.7-41.9 MiB/s (medians of two sets of 5
alternated runs, `evidence/M9.2-bench/stats.txt`, `evidence/AUDIT.1/session4/readahead/stats.txt`).

## Challenges

- `TimerTimeout()` bounds only the first kernel call of `open()`, so a FIFO open could hold a worker
  forever. Opens now run on bounded threads, and a late handle is closed at once.
- Plain TCP took seconds to notice a cut link. Heartbeats and an immediate reconnect fixed that.

## Accomplishments

Every feature has a QNX 8.0 test whose output is committed with `uname -a` from both nodes.
The protocol and policy decoders were fuzzed 30 minutes each: no crashes. A codelab teaches the
core technique: write a forwarding resource manager on QNX 8.0.

## What we learned

Resource managers make remoting transparent without kernel changes; honest failure is the hard part.

## What's next

Event-driven readiness, real boards.

## Built with

C17, QNX SDP 8.0, qcc, QNX resource manager framework, OpenSSL 3 (as shipped with QNX 8.0), slog2, QNX
security policies, QEMU, libFuzzer, Python.
