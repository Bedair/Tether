# M0 result: **GO**

Date: 2026-11-20. Every item was built with `qcc` (GCC 12.2.0, `-Vgcc_ntox86_64`, `-Wall -Wextra -Werror`) and
run on QNX 8.0 targets (`QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`, two QEMU 10.1.2 + KVM VMs on
WSL2). Timings are **QEMU, not representative**. Spike code: `spike/`. Environment: `docs/VERSIONS.md`.

GO rule (docs/PLAN.md): needs M0.2, M0.3 and M0.5. All three pass, and M0.6 and M0.7 pass as well, so no
fallback is needed.

| Item | Result | Evidence | Key facts |
|---|---|---|---|
| M0.1 abilities | PASS | `evidence/M0.1/` | Unprivileged `resmgr_attach()` fails with `EPERM`. Works as root (target `sudo`, passwordless for `qnxuser`, approved by the human) or with `sudo on -u qnxuser -A nonroot,allow,pathspace`. Ability: `PROCMGR_AID_PATHSPACE`. No image rebuild. |
| M0.2 local proxy | PASS 17/17 | `evidence/M0.2/` | `/net/local` attached with `_RESMGR_FLAG_DIR`, proxy drops to uid 1000 after attaching. `ls /net/local/dev` = `ls /dev` (57 entries); `head -c 16 /net/local/dev/zero` = 16 zero bytes; `ls -l` identical; devctl DIOT/DIOF/DIOTF round trips; devctl > 16 KB refused (`E2BIG`); `dd` 1 MiB; 20 concurrent `cat` clients; a fast request is served in 83 ms (most of it the test's python3 timers) while a slow one is held, and the slow one gets `ETIMEDOUT` at the 2 s deadline. No leaks. |
| M0.3 unblock | PASS 10/10 | `evidence/M0.3/` | `TimerTimeout(500 ms)` on a held read: `EINTR` after 500.9 ms. `SIGALRM` on a held read: 501.3 ms; on a held open: 500.8 ms. 30 held FIFO reads interrupted within 400 ms. Client killed mid-request, late open result closed. Afterwards: 0 OCBs, 0 jobs, 0 backend handles. |
| M0.4 second node | PASS | `evidence/M0.4/` | Node B = second unpack of the quick-start image, own disk, MAC `52:54:00:cf:bf:ee`, `scripts/qemu_b.sh`. A and B reach each other over ICMP and TCP. No rebuild, no host sudo. |
| M0.5 remote over TCP | PASS 15/15 | `evidence/M0.5/` | A's proxy at `/net/b` forwards to an exporter on B. Unchanged `cat`, `ls`, `ls -l`, `head`, `dd` work, and devctl across nodes changes B's device, not A's. **RTT:** ping avg 1.94 ms; open+read+close p50 4.38 ms, p99 6.58 ms, max 7.02 ms (local direct: p50 124 µs); 44.1 MiB/s with 64 KiB reads. **Link cut (B's interface down 8 s):** new open gets `ETIMEDOUT` in 2001.5 ms, held fd reads `ETIMEDOUT` at about 2000 ms each. **Exporter killed:** new open gets `EHOSTDOWN` in 1.8 ms, held handle gets `ENOTCONN` and stays failed after reconnect. |
| M0.6 TLS 1.3 | PASS 5/5 | `evidence/M0.6/` | `tls_probe` built with SDK OpenSSL 3.0.22 headers runs on the targets' OpenSSL 3.6.3 (`libssl.so.3`). Mutual TLS 1.3, `TLS_AES_256_GCM_SHA384`, Ed25519 node keys, SHA-256 fingerprint pinning, validity dates checked. Refused: unknown client certificate, wrong server pin, TLS 1.2. qcrypto not needed. |
| M0.7 credentials | PASS 9/9 | `evidence/M0.7/` | The exporter forks a worker per connection that calls `setgroups(0)`, `setgid`, `setuid` to the mapped uid, then checks that `setuid(0)` fails. With mapping to uid 1000: a root-only 0600 device and another user's device get `EACCES`, the mapped user's device opens. Remapping to 1001 flips the result. Control without the drop opens the root device: this is the failure Tether forbids. |

## What we learned (inputs for M2-M5; also in docs/DECISIONS.md)

1. **readdir is not read in QNX 8.0.** `read()` on a directory fails with `EISDIR`, and `readdir()` sends `_IO_READ`
   with `_IO_XTYPE_READDIR`. `/dev` is a union of many servers merged by the client library, so the exporter
   must use `opendir()`/`readdir()` and repack the entries. Forwarding one server's reply listed only `console`.
2. **`_IO_STAT` replies carry the stat form as the status** (`_STAT_FORM_T64_2008` = 3). Replying with `EOK`
   (0 = `_STAT_FORM_UNSET`) makes libc convert from a legacy layout, and the times come out wrong.
3. **QNX 8.0 has a `combo` connect callout** for `stat(path)` without an OCB, which allows a deferred reply.
   Combined `_IO_CONNECT_COMBINE` messages must be answered synchronously from the handler thread, because
   the library processes the io part after the open handler returns.
4. **`resmgr_open_bind()` works from a worker thread** with a saved `id` and `info` (it uses only those), so
   opens can be deferred too.
5. **`TimerTimeout()` bounds a worker's next kernel call only.** That covers read, write and devctl, but only
   path resolution for `open()`. A worker blocked in `open()` of a FIFO stays blocked until a writer appears
   (the client is answered at its deadline; the late handle is closed). Use `O_NONBLOCK` opens at the
   exporter, or a dedicated thread, in M3.
6. **Plain TCP recovers slowly after a cut** because of retransmission back-off: the first success came
   3.1 s after the link returned in the recorded run, and up to about 20 s in a trial run. The deadline still
   bounds every request, but M5's heartbeats and immediate reconnect are needed for fast recovery.
7. **TLS 1.3:** a refused client sees the rejection only at its first read, so a link counts as up only after an
   authenticated HELLO reply. The VMs run no NTP (B was about 17 s ahead of the host), so `tether keygen` must
   backdate `notBefore`.
8. `pidin` as a normal user hides root processes. Use `sudo pidin` in evidence.

## Open risks carried into M1+

- The spike protocol uses host byte order and raw `struct stat`/`dirent`; M2 defines a portable format.
- The exporter has no policy yet (spike only, plain TCP): never expose it outside the test bridge.
- The slow demo device is single-threaded, so its own queue can delay unrelated opens (seen in M0.3 trials).
