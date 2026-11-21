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

Each read is one request, so throughput grows with the read size; there is no read-ahead (v1).

## Failure detection and recovery (10 silent link cuts, `cut-runs.txt`)

Heartbeat 200 ms, down after 3 missed. The cut drops every packet from B on A with pf
(`tests/qnx/target/cut.py`); times are on A's clock and include the `pfctl` call.

| | min | mean | max | target |
|---|---|---|---|---|
| down verdict after the cut (ms) | 518.2 | 571.1 | 581.0 | 700 |
| first successful request after the link returns (ms) | 254.6 | 305.1 | 316.3 | 1000 |

Priority under load (M5.3) is measured separately: `evidence/M5.3/`.
