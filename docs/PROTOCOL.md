# Tether wire protocol, version 1

Implementation: `src/tetherd/proto.c` (encoder and decoder, portable C17). Tests: `tests/unit/test_proto.c`
(golden bytes, every truncation, limits) and the fuzzer `fuzz/fuzz_proto.c` with its corpus in
`fuzz/corpus/proto`. The M0 spike format (`spike/wire.h`) is unrelated and kept only for the record.

The protocol runs inside a TLS 1.3 connection with mutual certificate authentication (M4). Nothing in a
message identifies the sender: the peer is the node whose certificate the TLS layer authenticated.

## Conventions

- All integers are **big-endian**. Signed values are two's complement. No padding, no host structs, so
  x86_64 and aarch64 nodes interoperate. Checked by `tests/unit/test_wire_layout.c` (hand-written golden
  bytes for every message type and REPLY body, encoded from junk-filled structs and decoded from every
  start offset 0..7; it passes on the host and, built with qcc, on both QNX nodes) and by
  `tests/host/test_wire_portable.sh` (every wire byte goes through the byte-wise codec in `proto.c`).
- Lengths are always checked against the bytes actually present. A message that is shorter or longer
  than its fields say, or that has an illegal value, is rejected. The receiver then sends `ERROR` (if it
  can) and closes the connection: a peer that breaks framing is not trusted to continue.
- Paths are absolute, 1 to 1023 bytes, with no NUL byte, no empty component (`//`), no `.` or `..`
  component and no trailing `/` (except `/` itself). The decoder rejects anything else before the policy
  sees it, so a peer cannot escape an export with `..`.

## Frame header (20 bytes)

| Offset | Size | Field | Rule |
|---|---|---|---|
| 0 | 4 | magic | `0x54455448` ("TETH") |
| 4 | 1 | version | `1` |
| 5 | 1 | type | 1..10, see below; anything else is rejected |
| 6 | 1 | flags | bit 0 `NONBLOCK` (answer `EAGAIN` instead of waiting); other bits must be 0 |
| 7 | 1 | prio | client thread priority, 0 = not given (used by the priority feature, M5.3) |
| 8 | 4 | id | request id chosen by the client; replies echo it |
| 12 | 4 | deadline_ms | requests: time budget at the server; replies: 0 |
| 16 | 4 | len | payload bytes that follow; must be <= the receiver's `max_msg_bytes` (at most 65600) |

## Message types

| Type | Name | Direction | Payload |
|---|---|---|---|
| 1 | HELLO | client -> server | u16 proto_min, u16 proto_max, u16 name_len, name (1..63 of `[A-Za-z0-9._-]`) |
| 2 | OPEN | client -> server | u32 oflag, u32 mode (<= 07777), u16 path_len, path |
| 3 | IO | client -> server | u32 handle, u8 op, u8 whence, u16 reserved (0), u32 count, i64 offset, u32 data_len, data |
| 4 | DEVCTL | client -> server | u32 handle, u32 dcmd, u32 out_max (<= 16384), u32 data_len (<= 16384), data |
| 5 | CLOSE | client -> server | u32 handle (non-zero) |
| 6 | CANCEL | client -> server | u32 id of the request to cancel; no reply |
| 7 | REPLY | server -> client | i32 status, then a body that depends on the request (below) |
| 8 | ERROR | either | i32 errno (wire value > 0), u16 text_len (<= 255), text (no NUL) |
| 9 | PING | either | u64 sender timestamp |
| 10 | PONG | either | u64 timestamp copied from the PING |

The name in HELLO is informative (logs); the server never uses it for identity or permission decisions.

### IO operations

| op | Name | Rules |
|---|---|---|
| 1 | READ | handle != 0, count 1..65536, no data |
| 2 | WRITE | handle != 0, count 0, data 0..65536 bytes |
| 3 | LSEEK | handle != 0, whence 0 SET / 1 CUR / 2 END, offset, no data |
| 4 | FSTAT | handle != 0, no data |
| 5 | READDIR | handle != 0, count 1..65536 (reply size wanted), no data |
| 6 | STATPATH | handle 0, data = path (stat of a path without opening it) |
| 7 | POLL | handle != 0, count = conditions wanted (bit 0 IN, bit 1 OUT, bit 2 PRI; at least one, no other bits), no data. The server waits with `poll()` until one is met or shortly before the deadline (it keeps 1/10 of the budget, at most 100 ms, for the reply) |
| 8 | PREAD | handle != 0, count 1..65536, offset >= 0, whence 0, no data. Positional read (`pread()`): the handle's position is neither used nor moved. Only on a handle the OPEN reply marked as a regular file; anything else gets `ESPIPE` without being read |

POLL (added 2026-11-21 for M7.3, still protocol version 1: nothing was released before it) is the readiness
long-poll behind remote `select()`, `poll()` and `ionotify()`. The server needs `read` in the export's `ops`
for IN or PRI and `write` for OUT. A cancel interrupts the wait.

PREAD (added 2026-11-22 for M9.2, still protocol version 1: nothing was released before it) carries the
proxy's read-ahead. Several PREADs of one handle may be in flight at once and the server runs them on
separate threads, which is why they name their offset instead of using the handle's position. The server
needs `read` in the export's `ops` and audits them as `op=pread`. It refuses PREAD on devices, FIFOs and
other servers (`ESPIPE`), so read-ahead can never take data a client did not ask for.

Fields an operation does not use (whence, offset) must be 0.

### REPLY bodies

`status < 0` means failure (`-errno`, wire values below) and the body is empty. Otherwise:

| Request | status | Body |
|---|---|---|
| HELLO | chosen protocol version | u16 name_len, server node name |
| OPEN | flags: bit 0 the export is `reopen: stateless` (the client may reopen the path after a reconnect), bit 1 the opened object is a regular file (PREAD allowed); no other bits | u32 handle (non-zero; meaningful only on this connection) |
| CLOSE, WRITE | bytes written for WRITE, else 0 | none |
| READ, PREAD | bytes read | u32 data_len (= status), data |
| READDIR | number of entries (0 = end of directory) | u32 data_len, entries: u64 ino, u16 name_len (1..255), name (no `/`, no NUL) |
| LSEEK | 0 | i64 new offset |
| FSTAT, STATPATH | 0 | 96-byte stat (below) |
| DEVCTL | 0 | i32 ret_val, u32 data_len (<= 16384), data |
| POLL | conditions met: bit 0 IN, 1 OUT, 2 PRI, 3 ERR, 4 HUP (0 = none before the wait ended); no other bits | none |

Stat (96 bytes): u32 mode, u32 uid, u32 gid, u32 nlink, u64 size, u64 ino, u64 dev, u64 rdev, u64 blocks,
u32 blksize, i64 atime, i64 mtime, i64 ctime (seconds), u32 atime_ns, u32 mtime_ns, u32 ctime_ns (< 10^9).
`mode` uses the POSIX octal values (`0040000` directory, `0020000` character device, `0100000` regular
file, `0010000` FIFO, `0060000` block device, `0120000` link, `0140000` socket) plus the permission bits.

### Open flags (u32 oflag)

| Bits | Meaning |
|---|---|
| `0x0003` | access mode: 0 read-only, 1 write-only, 2 read-write (3 is rejected) |
| `0x0008` APPEND, `0x0010` NONBLOCK, `0x0100` CREAT, `0x0200` TRUNC, `0x0400` EXCL, `0x0800` NOCTTY | as POSIX |
| `0x1000` SYNC, `0x2000` DSYNC, `0x4000` DIRECTORY | as POSIX |
| `0x8000` PATHONLY | open without read or write access (stat or readdir style use) |

Any other bit is rejected.

## Wire errno values

Wire values are fixed and independent of the host's `errno.h` (QNX and Linux number errors differently).
Unknown local errors are sent as `EIO`.

| Value | Name | Value | Name | Value | Name |
|---|---|---|---|---|---|
| 1 | EPERM | 19 | ENODEV | 38 | ENOSYS |
| 2 | ENOENT | 20 | ENOTDIR | 39 | ENOTEMPTY |
| 4 | EINTR | 21 | EISDIR | 40 | ELOOP |
| 5 | EIO | 22 | EINVAL | 71 | EPROTO |
| 6 | ENXIO | 23 | ENFILE | 74 | EBADMSG |
| 7 | E2BIG | 24 | EMFILE | 75 | EOVERFLOW |
| 9 | EBADF | 25 | ENOTTY | 90 | EMSGSIZE |
| 11 | EAGAIN | 28 | ENOSPC | 95 | ENOTSUP |
| 12 | ENOMEM | 29 | ESPIPE | 104 | ECONNRESET |
| 13 | EACCES | 30 | EROFS | 107 | ENOTCONN |
| 14 | EFAULT | 32 | EPIPE | 110 | ETIMEDOUT |
| 16 | EBUSY | 34 | ERANGE | 111 | ECONNREFUSED |
| 17 | EEXIST | 36 | ENAMETOOLONG | 112 | EHOSTDOWN |
| | | | | 113 | EHOSTUNREACH |
| | | | | 125 | ECANCELED |

## Session

1. The client opens a TCP connection and completes the TLS 1.3 handshake (both sides present
   certificates; each side checks the other's SHA-256 fingerprint against its policy).
2. The client sends HELLO. The server answers REPLY with the chosen version and its node name, or ERROR
   (for example an unknown peer) and closes. The link counts as up only after this reply, because TLS 1.3
   reports a rejected client certificate only at the client's first read (M0 lesson 7).
3. Requests may be sent concurrently; replies come in any order and are matched by id. The server limits
   requests in flight per peer (`max_inflight_per_peer`) and answers the excess with `EAGAIN`. A
   well-behaved client never sees that: it sends at most its own window (`max_inflight` in its policy,
   default 16) and queues the rest locally, in order, within each request's deadline. CLOSE is not
   counted (the server does not count it either).
4. Either side sends PING every heartbeat interval (default 200 ms) and answers PING with PONG. A peer
   that misses 3 heartbeats is declared down; the connection is closed and every request in flight fails.
5. CANCEL asks the server to stop a request whose client gave up; the server sends no reply for it.
   Reconnect (client): on a down verdict the socket is closed and a new connection is tried at once;
   after a failed attempt the next one waits 100 ms, doubling to 2 s, reset on success. A request for a
   down peer brings the next attempt forward to at most 100 ms after the previous one. One TCP connect
   attempt gets a quarter of the peer's deadline (250-1000 ms), so a SYN lost during an outage cannot
   hold the first request after the link returns for long. Measured in `evidence/M5.1/`.
6. Connection limits at the server (M4.2): at most 8 connections may be in the TLS handshake at once
   (more are closed at once, audited as `too many pending handshakes`), the handshake must finish within
   5 s, and each peer may have **one** authenticated session. A second session is answered with ERROR
   `EBUSY` ("this peer already has a session ...") and closed, so a peer cannot multiply its per-peer
   limits by opening more connections. A proxy that reconnects after a link loss is admitted as soon as
   the old session has ended (the server ends it after 3 missed heartbeats).

## Error semantics seen by applications (decided after M0.3)

| Situation | errno |
|---|---|
| Tether's per-request deadline expired | `ETIMEDOUT` |
| The client unblocked itself (its own `TimerTimeout()` or a signal) | `EINTR` |
| Link lost while a handle is open | `ENOTCONN` (until the fd is closed) |
| Peer unreachable at open | `EHOSTDOWN` |
| Operation not supported over Tether | `ENOSYS` |
| devctl payload over 16 KB | `E2BIG` |
| Non-blocking open while the link is not up | `EAGAIN` |
| Denied by the exporter's policy | `EACCES` |

## Synthetic folders

Ancestor folders of exports (`/`, `/dev`, `/data`, ...) are synthesised by the exporter: they list only
the next component of each export the peer may use, and their stat has mode `040555`, inode 0, owner 0.
`tether ls <node>` relies on this: it descends synthetic folders and reports anything else as an export.
The mount point `/net/<node>` itself is answered by the proxy without a request.
