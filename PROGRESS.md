# Progress log

One line per completed task: `YYYY-MM-DD HH:MM | task | command | result | evidence path`.
Label results `host-verified` or `qnx-verified`. Never write `qnx-verified` without an evidence folder.

2026-11-20 | Setup: SDP 8.0, licence, qcc 12.2.0, QEMU 10.1.2 + KVM, QEMU target booted, SSH, hello-world | see docs/VERSIONS.md | qnx-verified (evidence recreated 19:02 from real checks) | evidence/00-smoke/
2026-11-20 | Tether handoff pack added | n/a | n/a | n/a
2026-11-20 19:04 | M0.1 abilities | evidence/M0.1/commands.txt | qnx-verified | evidence/M0.1/
2026-11-20 19:24 | M0.2 local proxy /net/local | ssh A 'sh spike/tests/m02_target.sh' | qnx-verified, 17/17 | evidence/M0.2/
2026-11-20 19:27 | M0.3 unblock (TimerTimeout, signals, client death) | ssh A 'sh spike/tests/m03_target.sh' | qnx-verified, 10/10 | evidence/M0.3/
2026-11-20 19:33 | M0.4 second node B | scripts/qemu_b.sh start; evidence/M0.4/commands.txt | qnx-verified | evidence/M0.4/
2026-11-20 19:37 | M0.5 remote proxy over TCP, link cut, RTT | spike/tests/m05_host.sh | qnx-verified, 15/15 | evidence/M0.5/
2026-11-20 19:40 | M0.6 TLS 1.3 mutual auth, pinned | spike/tests/m06_host.sh | qnx-verified, 5/5 | evidence/M0.6/
2026-11-20 19:41 | M0.7 worker drops to mapped uid | spike/tests/m07_host.sh | qnx-verified, 9/9 | evidence/M0.7/
2026-11-20 19:43 | M0.8 docs/M0_RESULT.md: GO | n/a | host-verified (document) | docs/M0_RESULT.md
2026-11-20 20:57 | Unattended-run setup: repo private, pre-push gate + hook, nodes_up (cold start of B tested), disk check, overnight reviewer loop, M0 lessons folded into PLAN/SPEC | scripts/prepush_check.sh negative test; scripts/nodes_up.sh | host-verified (gate caught key, deleted key, ELF, 6 MB file, SDK file) | n/a
