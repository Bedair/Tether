# Benchmarks

**QEMU, not representative.** Two QEMU x86_64 VMs (QNX 8.0 quick-start image, 2 vCPUs each) on one
laptop, bridged; ICMP ping between them averages about 1.9 ms (`evidence/M0.5/`). Real boards on a real
network will differ. Every number below comes from one run of `make bench`, recorded by
`make verify-qnx TESTS=M5.4` in `evidence/M5.4/bench/` (`summary.txt`, raw samples `lat-*.txt` in
microseconds, `cut-runs.txt`, `env.txt`). Re-run it with `make bench BENCH_OUT=<dir>`.

Tool: `bench/tether_bench.c` (built with qcc, runs on the node): it times ordinary POSIX calls on a
`/net/qnxqemu-b/...` path from node A (through Tether: TLS 1.3, policy checks, mapped user on B) and on the
same path locally on B. 1000 samples per case.

## Latency per operation (microseconds)

| Operation | remote p50 | p99 | p99.9 | max | local on B p50 | p99 |
|---|---|---|---|---|---|---|
| open + close (`/data/share/hello.txt`) | 3473 | 5391 | 10663 | 10663 | 24 | 110 |
| read 64 B (`/dev/zero`) | 1306 | 3214 | 4134 | 4134 | 2 | 31 |
| read 4 KiB (`/dev/zero`) | 1435 | 3269 | 3607 | 3607 | 2 | 41 |
| write 64 B (`/dev/null`) | 1304 | 3036 | 3627 | 3627 | 1 | 28 |
| lseek | 1327 | 3141 | 3904 | 3904 | 3 | 57 |
| stat | 1441 | 3315 | 3923 | 3923 | 24 | 88 |
| readdir (`/data/share`, opendir + all entries + closedir) | 8017 | 10250 | 18378 | 18378 | 102 | 259 |
| devctl `DCMD_DEMO_GET_STATS` (`/dev/demo_sensor`) | 1294 | 3212 | 3795 | 3795 | 2 | 33 |

One remote request costs about one network round trip plus TLS on both QEMU nodes (about 1.3 ms p50);
open + close is two requests, readdir several.

## Throughput (reading a 4 MiB file 16 times, MiB/s)

| Read size | remote | local on B |
|---|---|---|
| 4 KiB | 2.5 | 231.8 |
| 16 KiB | 7.6 | 748.7 |
| 64 KiB | 20.8 | 2016.6 |

These tables were measured before read-ahead (M9.2): each read was one request, so throughput grew with
the read size, and lseek on a regular file was a request. The current build reads regular files ahead;
see the next section.

## Read-ahead (M9.2): before and after

Same build, same nodes and files; A's `tetherd` with read-ahead (default) and with `-R` (off), 5 runs
each, alternated P N N P P N N P P N (`scripts/bench_readahead.sh`, which runs `scripts/bench.sh`, the
`make bench` script, with its latency and throughput parts). Median and min-max over the 5 runs; raw data
and every run's summary in `evidence/M9.2-bench/` (`stats.txt`). QEMU, not representative.

| Remote case | read-ahead off | read-ahead on |
|---|---|---|
| read 4 KiB blocks (MiB/s) | 2.4 (2.3-2.4) | 41.9 (40.7-42.1) |
| read 16 KiB blocks (MiB/s) | 7.4 (7.3-7.4) | 40.8 (40.3-41.5) |
| read 64 KiB blocks (MiB/s) | 20.2 (20.1-20.5) | 41.1 (40.6-41.4) |
| lseek on a regular file, p50 (us) | 1401 (1368-1548) | 2 (2-3) |
| read 64 B of `/dev/zero`, p50 (us) | 1368 (1331-1442) | 1384 (1304-1393) |
| open + close, p50 (us) | 3450 (3409-3605) | 3450 (3414-3503) |

A regular file opened read-only is read with positional requests of 64 KiB, up to 4 ahead of the reader,
so the throughput no longer depends on the read size; on these QEMU nodes it levels off near 41 MiB/s. The
position of such a file is kept on A, so lseek no longer crosses the network. Devices are never read ahead
(`/dev/zero` and the other device cases are unchanged within the run-to-run spread); `tests/qnx/M9.2.sh`
checks that a device returns exactly the readings it produced.

Audit re-run of the same comparison (AUDIT.1 session 4, 2026-11-23, after a cold boot of both nodes; same
script, `evidence/AUDIT.1/session4/readahead/stats.txt`): 4 KiB reads 2.4 (2.4-2.5) off against 41.7
(40.8-42.3) on, 16 KiB 7.5 (7.4-7.6) against 41.9 (41.8-42.4), 64 KiB 20.7 (20.3-20.9) against 42.3
(41.5-42.3) MiB/s; lseek p50 1355 against 2 us; device and other latencies unchanged within the spread.
The 64 KiB read-ahead figure is above the first set's spread, so the docs quote both sets (41.1-42.3).

## Failure detection and recovery (10 silent link cuts, `cut-runs.txt`)

Heartbeat 200 ms, down after 3 missed. The cut drops every packet from B on A with pf
(`tests/qnx/target/cut.py`); times are on A's clock and include the `pfctl` call.

| | min | mean | max | target |
|---|---|---|---|---|
| down verdict after the cut (ms) | 518.2 | 571.1 | 581.0 | 700 |
| first successful request after the link returns (ms) | 254.6 | 305.1 | 316.3 | 1000 |

Priority under load (M5.3) is measured separately: `evidence/M5.3/` (3 rounds per mode with aligned load, checks on the median) and `evidence/AUDIT.2/` (5 alternated runs per mode: median and spread in `stats.txt`).

## Audit re-run (AUDIT.1, 2026-11-22)

`make bench BENCH_OUT=evidence/AUDIT.1/bench` after a cold boot of both nodes, with the same build plus the
AUDIT.4 readiness fix (which no benchmark uses). Most numbers are within about 10 % of the tables above:
read 64 B p50 1213 us, open + close 3148 us, readdir 8287 us, devctl 1291 us; 64 KiB reads 21.7 MiB/s.
Outliers: write 64 B p99 6403 us (p99.9 26545 us), against 3036 us above. Link cuts: down verdict
479.9-582.6 ms, first successful request 176.1-342.6 ms. Across the four recorded runs of 10 cuts
(`evidence/M5.1/`, this table, `evidence/AUDIT.1/suite/M5.1/`, `evidence/AUDIT.1/bench/`) the verdict took
479.9-624.2 ms and recovery 176.1-397.9 ms, all inside the 700 ms and 1 s limits.

Second audit re-run (fresh session, 2026-11-22, after another cold boot, with the exporter's deadline
`EINTR` fix; `evidence/AUDIT.1/session3/bench/`; this boot's guest clocks measured 1.000 of real time):
read 64 B p50 1583 us, open + close 3744 us, readdir 10520 us, devctl 1923 us; 64 KiB reads 19.1 MiB/s,
4 KiB reads 2.1 MiB/s. Link cuts: verdict 558.0-606.7 ms, first successful request 291.3-345.5 ms; the
suite's M5.1 on the same boot: 497.1-565.9 ms and 230.6-301.2 ms. Across six recorded runs of 10 cuts the
verdict took 479.9-624.2 ms and recovery 176.1-397.9 ms; 64 KiB reads ran at 19.1-21.7 MiB/s in three
benchmark runs. Latencies vary by about 30 % between boots of the QEMU nodes (QEMU, not representative).

**Guest clocks.** The QEMU guests' clocks ran at about 0.94 of real time on this host during the audit
(QNX measures the TSC at boot against a timer QEMU emulates on the host's slewed clock;
`scripts/check_clock_rate.py`, `evidence/AUDIT.1/clock-rate.txt`). All times here are guest times, a few
per cent smaller than wall-clock time. The two nodes agreed within 0.3 %, which is what the cross-node
numbers depend on. Earlier runs did not record the calibration.

Third audit re-run (AUDIT.1 session 4, fresh session, 2026-11-23, cold boot, the build with read-ahead;
`evidence/AUDIT.1/session4/bench/`; guest clocks 0.98 of real time, the nodes within 0.19 %): read 64 B
p50 1361 us, open + close 3370 us, readdir 8029 us, devctl 1323 us, lseek 2 us (kept on A since M9.2);
remote file reads 42.5, 42.1 and 42.0 MiB/s with 4, 16 and 64 KiB reads (read-ahead). Link cuts: verdict
562.2-591.0 ms, first successful request 297.4-325.0 ms; the suite's M5.1 on the same boot: 520.9-573.3 ms
and 254.4-305.3 ms. Across eight recorded runs of 10 cuts the verdict took 479.9-624.2 ms and recovery
176.1-397.9 ms, inside the 700 ms and 1 s limits (QEMU, not representative).
