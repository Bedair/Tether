# Limitations

Tether forwards resource-manager operations on paths. It is not a full replacement for Qnet and does
not try to be. These limits are deliberate (spec section 11) unless marked otherwise.

## Not supported, by design

- **No mmap or shared memory across nodes.** `mmap()` on a `/net/<node>/...` file returns `ENOSYS`.
- **No interrupts** and no hardware access other than through the exported device's own resource manager.
- **No forwarding of arbitrary kernel messages.** Only the operations listed in `docs/PROTOCOL.md`
  (open, close, read, write, lseek, devctl, stat, readdir) cross the link. Raw `MsgSend()` to a remote
  channel, pulses, `ConnectAttach()` to a remote node ID and similar Qnet features do not exist.
- **No real-time guarantee over the network.** Every request has a deadline and fails with `ETIMEDOUT`
  when it passes, but latency depends on the network. Measured numbers in this repository come from QEMU
  on a laptop and are labelled "QEMU, not representative".
- **Remote readiness (`select()`, `poll()`, `ionotify()`) is a long-poll, with limits** (M7.3,
  `tests/qnx/M7.3.sh`). Input, output and out-of-band conditions are forwarded; tested on QNX are input and
  output with `select()`, `poll()` (`POLLIN`, `POLLOUT`) and `ionotify()`. Readiness seen by the proxy is remembered until the next read, write or devctl on
  that handle, so another reader of the same device on B can make a "readable" answer stale (`tests/qnx/M7.3.sh` §7c; the read then
  waits up to the deadline, as without Tether). At most a quarter of the peer's `max_inflight` long-polls run
  at once; more armed handles are polled in turn and may wake up to one deadline (default 2 s) late (`tests/qnx/M7.3.sh` §7b). Each
  long-poll is one audit record per deadline window. A lost link wakes every waiting client; its next call
  reports `ENOTCONN`.
- **No broadcast discovery.** Peers are configured statically in the policy file.
- **Stateful handles do not survive a link loss.** An fd opened before the link dropped fails with
  `ENOTCONN` until it is closed, unless the export is marked `reopen: stateless`.
- **The exported device's own errors are forwarded unchanged.** For example, when Tether's deadline
  interrupts opens that are blocked on a FIFO, QNX's pipe manager answers other opens of that FIFO that
  arrive at the same moment with `EBUSY`. This happens without Tether too (`tests/tools/fifo_busy.c`,
  `tests/qnx/fifo_ebusy.sh`, a platform observation, `evidence/fifo_ebusy/`). Tether neither hides nor
  retries such errors.
- **A device that is slow to close keeps its slot.** The exporter closes released handles on a separate
  thread, so a slow or hung device never stalls the link; until that `close()` returns, the handle still
  counts toward the peer's `max_open_per_peer` (`tests/qnx/M3.2.sh` §6).
- **devctl payloads are limited to 16 KB** in each direction; larger requests get `E2BIG`.
- **A read returns at most 64 KiB.** A larger `read()` on a `/net` path returns 64 KiB (a short read);
  programs that loop until they have all the bytes (`cat`, `cp`, `dd`, stdio) are unaffected
  (`tests/qnx/M9.2.sh` §1).
- **Read-ahead keeps up to 256 KiB per handle of a regular file** (M9.2). Only regular files opened
  read-only are read ahead; devices, FIFOs and other servers never are (the exporter refuses it), so no
  device data is ever taken early (`tests/qnx/M9.2.sh` §3). The kept chunks are a snapshot: if another
  process on B rewrites bytes that A has already read ahead, A can read the older bytes for those chunks
  (appending is seen: §4). For such files, start A's `tetherd` with `-R` (no read-ahead), which also gives
  the old plain-read behaviour.
- **No certification claims** (functional safety or security).
- **Unauthenticated connection floods are bounded, not prevented.** Anyone who can reach the listen port
  can hold the 8 handshake slots (each for at most 5 s), which delays a *new* connection from a real peer
  during that time; established sessions keep working (measured in `evidence/M4.2/`). Restrict the port
  with a firewall to the peers' addresses where possible.

## Current state (updated as milestones land)

- M0 spike (`spike/`) only: plain TCP, no policy, host byte order. Never expose it outside the test bridge.
- Tested only on two QEMU x86_64 nodes running the QNX 8.0 quick-start image. The aarch64 build
  (`make build ARCH=aarch64`) compiles and links cleanly with `-Werror` and the wire format is checked to be
  layout independent (`evidence/M7.1/`), but no aarch64 binary has run: there is no aarch64 target and no
  Raspberry Pi run (decided 2026-11-20).
- The security policy (`config/secpol/tether.pol`, `docs/SECPOL.md`) confines only Tether's own processes on
  an otherwise unconfined development image, and names the test nodes' paths and uids. It is pushed at run
  time and is mutable; a product image needs a whole-system, non-mutable policy in its IFS.
