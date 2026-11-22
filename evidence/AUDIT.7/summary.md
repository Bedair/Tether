# AUDIT.7 final run

One sitting, 2026-11-22 15:56:38 - 16:12:03 (from `date`), HEAD fca8ec3, by a fresh audit session.

1. Cold boot: tetherd stopped, both QEMU VMs stopped (0 qemu-system processes left), then
   `scripts/nodes_up.sh` started both (BootTime A 14:56:40 UTC, B 14:57:01 UTC; boot calibrations
   2894.8 MHz on both, 1.000 of real time; clocks synced). `uname-and-boot.txt`: QNX 8.0.0 x86_64 on both.
2. `make verify-host`: OK (exit 0).
3. `make verify-qnx EVIDENCE_ROOT=evidence/AUDIT.7/suite`: OK, 21 tests, 331 checks passed, 0 failed
   (`suite/verify-qnx-summary.txt`).
4. `make docs-check`: OK (codelab, evidence map 32 rows, Devpost 596 words, demo script).

Full output of steps 1-4: `output.txt`; commands: `commands.txt`.
