# Demo video script (target 2:45, limit 3:00)

Real footage only, running on QNX 8.0 (two QEMU nodes; the Raspberry Pi scene was dropped on 2026-11-20).
Produced unattended: asciinema recordings rendered to MP4 with burned-in captions (docs/PLAN.md M8). No copyrighted music, no QNX logos or other trademarks.
Readable terminal font, 1080p, short captions. Claude Code keeps this file in sync with what actually works.

| Time | Show | Voice-over (draft) |
|---|---|---|
| 0:00-0:15 | Text card: "QNX 8.0 removed Qnet." Then two terminals, node A and node B | "Qnet let one QNX machine use another's devices as if they were local. QNX 8.0 removed it, and it had real security problems." |
| 0:15-0:40 | Node B's policy file, 10 lines. `tether status` on A shows B connected over TLS | "Tether brings the idea back, done safely. Node B exports only what its policy lists, over authenticated, encrypted links." |
| 0:40-1:05 | On A: `ls /net/b/dev`, then the unchanged demo client reading `/net/b/dev/demo_sensor`; `uname -a` on both nodes | "An unchanged program on node A opens a device on node B. Underneath is a QNX resource manager and native message passing. No kernel changes." |
| 1:05-1:30 | A denied write, then a forged peer; both refused; `tether audit --tail` shows them | "Permissions are decided by the exporting node, never by what a peer claims. Every denial is logged." |
| 1:30-1:55 | Cut the link: client returns an error within the deadline; link returns; `.status` shows recovery | "Qnet could hang when the network failed. Tether fails fast, with a clear error and a measured detection time." |
| 1:55-2:20 | Benchmark table: latency percentiles, detection time, fuzzing hours, test count. Optional: priority test chart | "Measured, fuzzed and tested. A high-priority remote read keeps its latency under load." |
| 2:20-2:45 | Both QEMU nodes side by side: `uname -a`, the same `tetherd` binary, `tether status` after a `tetherd` restart on B; the codelab title | "Pure user space on stock QNX 8.0: restart it, and only the affected requests fail. The codelab shows how to build one." |
| 2:45-3:00 | Title card with repo URL and licence | "Tether: Qnet's idea, done safely, for QNX 8.0." |

Shot checklist: `uname -a` on both nodes visible; licence visible in the repo; no personal data or employer names on screen.
