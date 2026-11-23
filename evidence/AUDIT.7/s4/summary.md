# AUDIT.7 final run, session 4 (fresh audit session after M9)

Start 2026-11-23 02:30:45 CET at commit 49652ab; end 2026-11-23 02:47:08 CET. One sitting.

1. Cold boot: both VMs stopped (stopped at 2026-11-23 02:30:49; qemu processes: 0), then scripts/nodes_up.sh booted them
   (BootTime inside the run, uname-and-boot.txt; clock-rate check OK, within 0.66 %).
2. make verify-host: OK.
3. make verify-qnx EVIDENCE_ROOT=evidence/AUDIT.7/s4/suite: OK, 22 tests, 354 checks, 0 failed (suite/verify-qnx-summary.txt).
4. make docs-check: OK.

Both targets: QNX 8.0.0 (uname-and-boot.txt). Result: PASS.
