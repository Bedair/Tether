# AUDIT.4: remote readiness (M7.3), claims against tests

Every statement about remote `select()`/`poll()`/`ionotify()` in the docs, and the section of
`tests/qnx/M7.3.sh` that checks it. Runs: `evidence/AUDIT.4/before-fix/` (new §7b on the committed proxy:
fails), `after-fix/`, `after-fix-2/`, `evidence/M7.3/` (single runs, pass) and the full suite
`evidence/AUDIT.4/full-run/` (see output there).

| Claim | Where | Test |
|---|---|---|
| Unchanged `select()`, `poll()`, `ionotify()` on another node's device wake when B's FIFO gets data | README.md:120, THREAT_MODEL row 4, EVIDENCE_MAP 31 | §1 (all three, 1.5 s write), §2 (data already there) |
| Output readiness (`POLLOUT`) forwarded and tested | LIMITATIONS.md:17-18 | §4 (`/dev/null` writable, all three) |
| Out-of-band (`POLLPRI`) forwarded, not tested | LIMITATIONS.md:17-18 | stated as untested in the doc; no claim of a test |
| Long-poll, no busy loop; one audit record per deadline window | README.md:129-130, LIMITATIONS.md:21-22, THREAT_MODEL row 4 | §3 (6 s without data: ready=0, 2-5 POLL records audited) |
| Unchanged Python `select.select()` | THREAT_MODEL row 4 (via PROGRESS M7.3) | §6 |
| Readiness remembered until the next read/write/devctl; another reader on B can make it stale; the read then waits up to the deadline | LIMITATIONS.md:18-20 | §7c (new in AUDIT.4): ready=1, B reads the data, A's read ends with `ETIMEDOUT` at the deadline |
| At most a quarter of `max_inflight` long-polls at once; more armed handles polled in turn, may wake up to one deadline late | LIMITATIONS.md:20-21 | §7b (new in AUDIT.4): 24 armed, 16 in flight, the handle armed first sees data within 2.5 s. **Failed before the fix** (never polled), fixed in `src/tetherd/proxy.c` `armed_to_tail_locked()` |
| A killed client leaves nothing in flight | THREAT_MODEL row 4 | §7 |
| A lost link wakes every waiting client; the next call reports `ENOTCONN` | LIMITATIONS.md:22-23, THREAT_MODEL row 4 | §8 (B's tetherd killed during `select()`) |
| Write-to-wake 2.3 ms p50 remote vs 0.1 ms local (QEMU) | PROGRESS M7.3 only (not in README/DEVPOST) | §5 (20 runs) |
| Readiness on the exporting node: `poll()` bounded by the deadline, interrupted by a cancel | EVIDENCE_MAP 32 | §3, §7 |

Result: every claim has a test; two had none before this audit (§7b, §7c), and both found a real defect:
§7b (armed handles beyond the cap never polled; fixed in `src/tetherd/proxy.c` `armed_to_tail_locked()`)
and §7c (the read ended after 4007-4009 ms instead of at the 2 s deadline: B's `TimerTimeout()` made the
pipe manager answer `EINTR`, B forwarded it, Python's `os.read()` retried, and the retry ran into A's
deadline; fixed in `src/tetherd/exporter.c` `job_finish()`: an `EINTR` at the deadline is `ETIMEDOUT`;
`before-fix-7c/` 21/22, `after-fix-7c/` 22/22). Status: not experimental, once a full run passes.
