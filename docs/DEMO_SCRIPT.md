# Demo video script (2:46, limit 3:00)

The terminal scenes are real footage on QNX 8.0 (two QEMU nodes; the Raspberry Pi scene was dropped on
2026-11-20). The opening, the architecture diagram, the Qnet vs Tether table and the end card are drawn
locally by `scripts/render_video.py` (Pillow shapes and text, no logos, no third-party images); the two
chart scenes are drawn by the same script from committed evidence files only (their paths are on screen).
The caption column is also the voice-over: `scripts/voice.py` speaks each sentence locally with Piper
(voice `en_US-ljspeech-high`), and each sentence is burned in while it is spoken. No music.
Exact commands: `release/BUILD_VIDEO.md`. Claude Code keeps this file in sync with what actually works.

Every terminal scene is one short script on the host, `demo/NN-name.sh`. It prints each command as typed
on the node (`node-a$`, `node-b$`) and runs it there over SSH, so the footage is the real output. On the
nodes each command starts in `~/tether/demo` (the helper scripts of `demo/node/`, which do any `sudo`
themselves) with `/data/tether/bin` on `PATH`. Setup is off-screen: `make build`, `scripts/deploy.sh`,
`demo/00-setup.sh` (B exports only `demo/policy-b.yaml.in`: the demo sensor, `/dev/zero`, `/dev/null`
and `/data/share`; no test devices). `tests/qnx/M8.3.sh` runs every scene on QNX and checks that each
shows what its caption says; the last passing transcript is `evidence/M8.3/output.txt`. `make docs-check`
checks that every command listed below occurs in that transcript (`scripts/check_demo_script.py`).

| Time | Scene | Show | Caption (also the voice-over) |
|---|---|---|---|
| 0:00-0:21 | opening | Drawn sketch: a robot with a compute board and a sensor board on one Ethernet link; "QNX 8.0 removed Qnet" | "A robot may have a compute board and a sensor board. Qnet let a QNX program on one board use the other board's devices as if they were local. QNX 8.0 removed Qnet, which had documented security weaknesses. So on QNX 8.0, the compute board can no longer simply open the sensor board's devices." |
| 0:21-0:40 | architecture | Drawn diagram: unchanged app -> proxy resource manager -> TLS 1.3 mutual-auth link -> exporter policy check -> worker as mapped unprivileged user -> device | "Tether brings the idea back, done safely. An unchanged app talks to a QNX resource manager. A mutually authenticated TLS 1.3 link carries each request to node B, where the exporter checks its policy and acts as an unprivileged user." |
| 0:40-0:46 | 01-nodes | `uname -a` on both nodes | "Here are two QEMU nodes, both running QNX 8.0." |
| 0:46-0:56 | 02-export | B's export entry for the demo sensor; `tether status` and `tether ls` on A | "Node B exports only what its policy lists. Node A sees the link to B up, and the exports it may use." |
| 0:56-1:07 | 03-use | On A: `ls` of B's `/dev`, the unchanged demo client reading B's sensor, `cat` of a file on B | "Unchanged programs on node A now use node B's devices and files: ls, the demo client, and cat. There are no kernel changes." |
| 1:07-1:21 | 04-deny | A denied devctl, a path that is not exported, a certificate that is not pinned; B's audit log shows all three | "Node B decides every permission. A devctl that is not on the allowlist, a path that is not exported, and a certificate that is not pinned are all refused. Every denial is logged." |
| 1:21-1:33 | 05-cut | A silent link cut: detection, the request during the cut fails with `EHOSTDOWN`, the first one after it succeeds; `.status` | "Now a silent link cut. Heartbeats detect it, a request during the cut fails with a clear error, and the link recovers by itself." |
| 1:33-1:51 | chart-latency | Charts from committed data: remote vs local latency per operation; link-cut detection and recovery over 10 runs | "Measured on QEMU, not representative. A remote read takes about 1.3 ms at the median, against microseconds locally. Over ten silent cuts, the link was declared down within 0.6 s, and recovered in about 0.3 s." |
| 1:51-2:13 | chart-priority | Charts from committed data: priority propagation (5 runs per mode); fuzzing totals | "With priority propagation and the same load, a high-priority remote read took 4.2 ms at the median, a low-priority one 12.9 ms. Unloaded: 5.1 ms, so it keeps its latency. Each decoder was fuzzed for 30 minutes without a crash." |
| 2:13-2:22 | 06-restart | B's `tetherd` killed with SIGKILL and started again; A's status and a read work again | "Tether is pure user space. Kill it on node B and start it again, and node A reconnects by itself." |
| 2:22-2:39 | compare | Drawn table: Qnet vs Tether on authentication, permissions, failure behaviour, discovery, kernel coupling | "Qnet versus Tether: authenticated nodes instead of trusted user IDs, explicit and bounded failures, static peers, and no kernel coupling. A codelab shows how to build a forwarding resource manager on QNX 8.0." |
| 2:39-2:46 | end | End card: name, pitch, repository URL, licence | "Tether: Qnet's idea, done safely, for QNX 8.0. Apache-2.0." |

## Commands per scene

Scene 01-nodes: `demo/01-nodes.sh`
```
node-a$ uname -a
node-b$ uname -a
```

Scene 02-export: `demo/02-export.sh`
```
node-b$ ./show-export /dev/demo_sensor
node-a$ tether status
node-a$ tether ls qnxqemu-b
```

Scene 03-use: `demo/03-use.sh`
```
node-a$ ls /net/qnxqemu-b/dev
node-a$ demo-client /net/qnxqemu-b/dev/demo_sensor read
node-a$ cat /net/qnxqemu-b/data/share/hello.txt
```

Scene 04-deny: `demo/04-deny.sh`
```
node-a$ demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5
node-a$ cat /net/qnxqemu-b/etc/passwd
node-a$ ./rogue-peer
node-b$ ./denials 3
```

Scene 05-cut: `demo/05-cut.sh`
```
node-a$ ./cut-link
node-a$ grep -E '^(state|link_losses|last_outage_ms):' /net/qnxqemu-b/.status
```

Scene 06-restart: `demo/06-restart.sh`
```
node-b$ ./restart-tetherd
node-a$ tether status
node-a$ cat /net/qnxqemu-b/data/share/hello.txt
```

Helpers on the nodes (`demo/node/`): `show-export` prints one entry of B's demo policy; `rogue-peer` makes a
new key and certificate named `qnxqemu-a` (not pinned on B) and says HELLO to B with the `evil-peer` test
client; `denials` prints the last denials of `tether audit --denied` in two short lines each; `cut-link`
runs one silent cut with `tests/qnx/target/cut.py` and prints its raw result line as four short lines;
`restart-tetherd` kills B's `tetherd` with SIGKILL and starts it again as uid `tether`.

Shot checklist: `uname -a` on both nodes visible; licence on the end card; no personal data, host paths or
employer names on screen; only addresses on the QEMU test bridge (192.168.122.0/24). Checked frame by frame
in `evidence/VIDEO.7/`.
