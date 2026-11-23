# AUDIT.1 session 4 (fresh audit session after M9), 2026-11-23 01:28:52 CET

Commit at start: 49de539. Both VMs stopped (cold-stop.txt: stopped at 2026-11-23 01:28:53, then no qemu process), then booted by the
README quickstart inside scripts/clean_checkout.sh (BootTime in boot-and-uname.txt).

| Run | Result | Evidence |
|---|---|---|
| clean checkout + README quickstart (cold) | 0 failures, 67 s | quickstart-cold/, output.txt |
| make verify-qnx | 22 of 22 tests, 0 failed | suite/verify-qnx-summary.txt |
| make bench | 0 failed cases; cuts 562.2-591.0 ms / 297.4-325.0 ms | bench/summary.txt |
| read-ahead before/after, 5+5 alternated | 4 KiB 2.4 -> 41.7, 64 KiB 20.7 -> 42.3 MiB/s | readahead/stats.txt |
| libFuzzer 30 min per decoder | exit 0, no crash files | fuzz/ |
| make verify-host, make docs-check (host) | OK | (re-run in AUDIT.7) |

Claims: docs/CLAIMS_AUDIT.md ("S4:"). Corrected: read-ahead throughput (README, DEVPOST: both sets),
README cut-run count (eight runs). Logged in docs/DECISIONS.md (2026-11-23). QEMU, not representative.
