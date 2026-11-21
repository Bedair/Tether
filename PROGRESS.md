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
2026-11-20 21:05 | M1.1 repo scaffold: LICENSE (Apache-2.0), NOTICE, .gitignore, Makefile | evidence/M1.1/commands.txt | host-verified | evidence/M1.1/
2026-11-20 21:05 | M1.2 make doctor: SDK, qcc 12.2.0, OpenSSL headers, QEMU, KVM, tools, both nodes QNX 8.0.0, clock skew <= 2 s, disk stop | make doctor | host-verified (reads both targets over SSH; caught B 3 s off before resync) | evidence/M1.2/
2026-11-20 21:05 | M1.3 make build (qcc) + make verify-qnx (deploy, sha256 match on both nodes, cross-node read) | make verify-qnx | qnx-verified, 26/26 | evidence/M1.3/
2026-11-20 21:05 | M1.4 make verify-host: shellcheck, no-TODO, unit tests, host script tests, fuzz smoke | make verify-host | host-verified | evidence/M1.4/
2026-11-20 21:05 | M1.5 docs: LIMITATIONS, PROTOCOL (placeholder until M2); PROGRESS, BLOCKERS, DECISIONS, SOURCES exist; make docs-check | make docs-check | host-verified | evidence/M1.5/
2026-11-20 21:12 | M2.1 protocol v1 encoder/decoder (big-endian, strict bounds, round-trip), docs/PROTOCOL.md | make -s -f mk/host.mk unit | host-verified, 274 checks; also compiles with qcc x86_64 + aarch64 | evidence/M2.1/
2026-11-20 21:19 | M2.3 policy parser/validator + tether check-policy, 28 invalid fixtures, docs/POLICY.md | bash tests/host/test_check_policy.sh; make verify-qnx TESTS=M2.3 | host-verified (132 checks) and qnx-verified (qcc build on node A, 30/30, output identical to host) | evidence/M2.3-host/, evidence/M2.3/
2026-11-20 21:39 | M3.1 proxy (tetherd): /net/<peer> attach, open/read/write/lseek/fstat/stat/readdir/devctl over TLS 1.3, combined messages, deferred replies, deadlines; non-root (uid 900, pathspace only); EINTR on client signal/TimerTimeout, ETIMEDOUT on deadline | make verify-qnx TESTS=M3.1 | qnx-verified, 25/25 | evidence/M3.1/
2026-11-20 21:44 | M3.2 exporter: export/op/devctl allowlists, worker as mapped user (B's permissions apply), non-root listener (uid 900, setuid:901-902, setgid:900-902), limits (open handles EMFILE, in-flight EAGAIN), denials audited | make verify-qnx TESTS=M3.2 | qnx-verified, 21/21 | evidence/M3.2/
2026-11-20 21:49 | M3.3 FIFO/blocking open: 20 held opens ETIMEDOUT at 2 s, normal reads meanwhile <= 3 ms, slots freed (blocked open() interrupted), no FIFO fd left after the writer | make verify-qnx TESTS=M3.3 | qnx-verified, 7/7 | evidence/M3.3/
2026-11-20 21:49 | M3.4 unchanged tools across nodes: ls, ls -la, cat, head, wc, grep, od, cp, dd (512/4K/64K, read and write), find, python3, demo client | make verify-qnx TESTS=M3.4 | qnx-verified, 15/15 | evidence/M3.4/
2026-11-20 21:49 | M3.5 examples/demo-sensor + demo-client: local and remote read/watch/stats/rate, remote CALIBRATE refused; remote open+read+close p50 4765 us (4.8 ms; QEMU, not representative) vs local p50 23 us (evidence/M3.5/output.txt) | make verify-qnx TESTS=M3.5 | qnx-verified, 7/7 | evidence/M3.5/
2026-11-21 11:50 | M2.2 fuzz campaign 30 min per fuzzer (proto 1.02e9 runs, policy 3.0e7 runs), 0 crashes; earlier policy finding bf9122ba (empty devctl_allow accepted) fixed, regression in corpus + unit test + fixture 29 | scripts/fuzz_campaign.sh 1800 1800; make verify-host | host-verified (policy change also qcc-built and re-checked on QNX: M2.3 31/31, M3.2 21/21 into logs/review) | evidence/M2.2/
2026-11-21 12:01 | M4.1 TLS 1.3 mutual auth, pinned fingerprints, tether keygen: Ed25519 0600 key, CN, notBefore -24 h, fingerprint = openssl's, no overwrite; TLS 1.2 refused (alert 70), no-cert client refused, pinned cert accepted; wrong server pin -> EHOSTDOWN with reason in .status; no key material in logs | make verify-qnx TESTS=M4.1 | qnx-verified, 16/16 | evidence/M4.1/
2026-11-21 12:17 | M4.2 negative tests: unpinned cert (CN=qnxqemu-a) refused, forged HELLO name ignored, denied path/devctl, oversized/'..' path/unknown type/request before HELLO -> connection closed, rate flood 5000 req -> ok=1078 EAGAIN=3922 (rate_per_s 500), second session per peer refused (new), 40 idle TCP connections -> 8 kept, 32 closed (new listener bound), root and uid-0 alias mapping refused; all audited | make verify-qnx TESTS=M4.2 | qnx-verified, 27/27 (full suite also re-run into logs/try: 9 tests OK) | evidence/M4.2/
2026-11-21 12:23 | M4.3 audit log: every request in B's file (time, peer, op, path, result, dur_us; mode 0640), the same records in slog2 (buffer set tetherd/audit, denials WARNING; forked workers and A's proxy log too; file=10 slog2=10), tether audit --tail/--denied/--peer/--follow; host test of the CLI 10/10 | make verify-qnx TESTS=M4.3; bash tests/host/test_audit_cli.sh | qnx-verified, 17/17 | evidence/M4.3/
