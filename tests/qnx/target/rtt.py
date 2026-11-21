#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Round trips open+read+close on a path (runs on a QNX node, often under `on -p <prio>`).
  rtt.py N PATH OUTFILE
Writes one sample per line (microseconds) to OUTFILE and prints
"rtt n=<N> prio=<own priority> p50=.. p90=.. p99=.. max=.. errors=<n>" (microseconds).
"""
import os
import sys
import time

n, path, out = int(sys.argv[1]), sys.argv[2], sys.argv[3]
samples, errors = [], 0
for _ in range(n):
    t = time.monotonic()
    try:
        fd = os.open(path, os.O_RDONLY)
        try:
            os.read(fd, 64)
        finally:
            os.close(fd)
        samples.append((time.monotonic() - t) * 1e6)
    except OSError:
        errors += 1
    time.sleep(0.005)
with open(out, "w") as f:
    for v in samples:
        f.write("%.0f\n" % v)
s = sorted(samples)


def pct(p):
    return s[min(len(s) - 1, int(p / 100.0 * len(s)))] if s else 0


print("rtt n=%d prio=%d p50=%.0f p90=%.0f p99=%.0f max=%.0f errors=%d" % (
    n, os.sched_getparam(0).sched_priority, pct(50), pct(90), pct(99), s[-1] if s else 0, errors))
