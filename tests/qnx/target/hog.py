#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""CPU load with a duty cycle (runs on a QNX node, started with `on -p <prio>`).
  hog.py BUSY_MS IDLE_MS SECONDS [aligned]
Spins for BUSY_MS, sleeps IDLE_MS, repeats for SECONDS. At a priority above a thread, it delays that
thread by up to BUSY_MS per cycle; a thread above it is not delayed.
With `aligned`, every cycle starts at a multiple of BUSY_MS+IDLE_MS on the node's monotonic clock, so
several hogs on one node are busy and idle at the same times (one per CPU leaves every CPU idle in the
same window). Without it, the hogs' relative phase is random and so is the load they make together.
"""
import sys
import time

busy, idle, secs = float(sys.argv[1]) / 1000.0, float(sys.argv[2]) / 1000.0, float(sys.argv[3])
aligned = len(sys.argv) > 4 and sys.argv[4] == "aligned"
period = busy + idle
end = time.monotonic() + secs
while time.monotonic() < end:
    t = time.monotonic()
    if aligned:
        phase = t % period
        if phase >= busy:  # in the idle window: wait for the next cycle start
            time.sleep(period - phase)
            continue
        stop = t - phase + busy
    else:
        stop = t + busy
    while time.monotonic() < stop:
        pass
    if not aligned:
        time.sleep(idle)
