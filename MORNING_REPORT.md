# Morning report (2026-11-20 session, M0 only)

## Done and verified on QNX 8.0 (QEMU, qcc 12.2.0)
- Setup evidence recreated from real checks: `evidence/00-smoke/`, `docs/VERSIONS.md`.
- M0.1 abilities: `evidence/M0.1/` (target sudo or `on -A nonroot,allow,pathspace`; no rebuild).
- M0.2 loopback proxy `/net/local`, 17/17: `evidence/M0.2/`.
- M0.3 unblock (TimerTimeout, signals, client death, no leaks), 10/10: `evidence/M0.3/`.
- M0.4 second node B (`scripts/qemu_b.sh`): `evidence/M0.4/`.
- M0.5 remote `/net/b` over TCP, link cut, exporter kill, RTT, 15/15: `evidence/M0.5/`.
- M0.6 TLS 1.3 mutual auth, pinned fingerprints, SDK OpenSSL, 5/5: `evidence/M0.6/`.
- M0.7 exporter worker drops to mapped uid, 9/9: `evidence/M0.7/`.
- M0.8 `docs/M0_RESULT.md`: **GO**.

## Host-verified only
- `docs/M0_RESULT.md`, `docs/DECISIONS.md`, `docs/SOURCES.md` updates (documents).

## Blocked / needs the human
- Nothing blocked. Please review: target sudo use (approved), node B's public key installed from its
  console with the documented default login, and the 48 GB image copy in `~/qnx800/images/qemu-b`.
- Node B needs `scripts/qemu_b.sh start` and `tb 'sudo -n hostname qnxqemu-b'` after a host reboot.

## Measured (QEMU, not representative)
- open+read+close across nodes p50 4.38 ms / p99 6.58 ms (local direct p50 124 us); 44.1 MiB/s; ping 1.94 ms.
- Link cut: error at the 2 s deadline; plain TCP recovery took 3.1 s (needs M5 heartbeats + reconnect).

## Next three tasks (M1, not started as instructed)
1. Repo scaffold: LICENSE (Apache-2.0), NOTICE, Makefile.
2. `make doctor` with fix hints (SDK, qcc, both VMs, disk).
3. `make build` / `make verify-qnx` wrapping the spike deploy and evidence scripts.

## Deadline risks
- M0 finished 2 days early. Main technical risks for M3: open() on blocking devices (O_NONBLOCK or an open
  thread) and the portable wire format for stat/dirent (M2, needed for aarch64 in M7).
