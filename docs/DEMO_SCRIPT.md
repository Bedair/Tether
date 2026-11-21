# Demo video script (target 2:45, limit 3:00)

Real footage only, running on QNX 8.0 (two QEMU nodes; the Raspberry Pi scene was dropped on 2026-11-20).
Produced unattended: asciinema recordings rendered to MP4 with burned-in captions (docs/PLAN.md M8; exact commands in `release/BUILD_VIDEO.md`). No copyrighted music, no QNX logos or other trademarks.
Readable terminal font, 1080p, short captions. Claude Code keeps this file in sync with what actually works.

Every scene is one command on the host: `scripts/demo.sh <scene>`. It prints each command as typed on
the node (`node-a$`, `node-b$`, `host$`) and runs it there over SSH, so the footage is the real output.
`tests/qnx/M8.3.sh` runs all scenes on QNX and checks that each shows what its caption says; the last
passing transcript is `evidence/M8.3/output.txt`. `make docs-check` checks that every command listed below
occurs in that transcript (`scripts/check_demo_script.py`). Before recording: `make build`,
`scripts/deploy.sh`, then `scripts/demo.sh setup` (policies, demo data, Tether started on both nodes).

| Time | Scene | Show | Caption (voice-over draft) |
|---|---|---|---|
| 0:00-0:10 | card | Text card: "QNX 8.0 removed Qnet." | "Qnet let one QNX machine use another's devices as if they were local. QNX 8.0 removed it, and it had documented security weaknesses." |
| 0:10-0:20 | 1 | `uname -a` on both nodes | "Two QNX 8.0 nodes. Tether brings the idea back, done safely." |
| 0:20-0:40 | 2 | Node B's export entry for the demo sensor; `tether status` on A shows B up | "Node B exports only what its policy lists, over TLS 1.3 with mutual authentication." |
| 0:40-1:05 | 3 | On A: `ls` of B's `/dev`, the unchanged demo client reading B's sensor, `cat` of a file on B | "Unchanged programs on node A use node B's devices. Underneath is a QNX resource manager. No kernel changes." |
| 1:05-1:30 | 4 | A denied devctl, a denied path, a certificate that is not pinned; `tether audit` on B shows all three | "The exporting node decides every permission, never what a peer claims. Every denial is logged." |
| 1:30-1:55 | 5 | A silent link cut: the request during the cut fails with `EHOSTDOWN`, the first one after it succeeds; `.status` | "Qnet could hang when the network failed. Tether fails fast, with a clear error, and recovers by itself." |
| 1:55-2:20 | 6 | The committed benchmark summary, the priority result and the fuzzing totals | "Measured on QEMU, not representative. A high-priority remote request keeps its latency under load. Each decoder was fuzzed for 30 minutes." |
| 2:20-2:40 | 7 | B's `tetherd` killed and restarted; A's status and a read work again; the codelab title | "Pure user space: restart it, and A recovers by itself. The codelab shows how to build one." |
| 2:40-2:45 | card | Title card with repo URL and licence | "Tether: Qnet's idea, done safely, for QNX 8.0. Apache-2.0." |

## Commands per scene

`<ip-b>` is node B's address (`logs/ip_b`) and `<fp-b>` its certificate fingerprint; both are filled in
by `scripts/demo.sh`.

Scene 1: `scripts/demo.sh 1`
```
node-a$ uname -a
node-b$ uname -a
```

Scene 2: `scripts/demo.sh 2`
```
node-b$ sudo -n sed -n '/path: \/dev\/demo_sensor/,/priority/p' /data/tether/etc/policy.yaml
node-a$ /data/tether/bin/tether status
```

Scene 3: `scripts/demo.sh 3`
```
node-a$ ls /net/qnxqemu-b/dev
node-a$ /data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor read
node-a$ cat /net/qnxqemu-b/data/share/hello.txt
```

Scene 4: `scripts/demo.sh 4`
```
node-a$ /data/tether/bin/demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5
node-a$ cat /net/qnxqemu-b/etc/passwd
node-a$ rm -rf /tmp/rogue; /data/tether/bin/tether keygen qnxqemu-a /tmp/rogue > /dev/null; sudo -n /data/home/qnxuser/tether/tests/evil-peer <ip-b> 7755 /tmp/rogue/node.crt /tmp/rogue/node.key <fp-b> hello
node-b$ sudo -n /data/tether/bin/tether audit -c /data/tether/etc/policy.yaml --denied --tail 3
```

Scene 5: `scripts/demo.sh 5`
```
node-a$ sudo -n timeout 60 python3 tether/tests/cut.py 1 /net/qnxqemu-b <ip-b> 7755 3 /net/qnxqemu-b/data/share/hello.txt
node-a$ grep -E '^(state|connects|link_losses|last_outage_ms|rtt_us):' /net/qnxqemu-b/.status
```

Scene 6: `scripts/demo.sh 6`
```
node-host$ grep -E 'op=(open|read64|devctl) ' evidence/M5.4/bench/summary.txt; grep 'bs=65536' evidence/M5.4/bench/summary.txt; grep '^link cut' evidence/M5.4/bench/summary.txt
node-host$ grep after-load evidence/M5.3/summary.txt
node-host$ for f in proto policy; do printf 'fuzz %s: ' $f; grep 'Done [0-9]* runs' evidence/M2.2/fuzz_$f.log | tail -1; done
```

Scene 7: `scripts/demo.sh 7`
```
node-b$ sudo -n slay -f tetherd; sleep 1; sudo -n sh -c 'nohup on -u tether -A nonroot,allow,setuid:901-902 -A nonroot,allow,setgid:900-902 /data/tether/bin/tetherd -c /data/tether/etc/policy.yaml > /tmp/tetherd.log 2>&1 &'; sleep 2
node-a$ /data/tether/bin/tether status
node-a$ cat /net/qnxqemu-b/data/share/hello.txt
node-host$ head -3 docs/CODELAB.md
```

Shot checklist: `uname -a` on both nodes visible; licence visible in the repo; no personal data or employer names on screen.
