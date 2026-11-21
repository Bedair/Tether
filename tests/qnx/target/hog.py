#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""CPU load with a duty cycle (runs on a QNX node, started with `on -p <prio>`).
  hog.py BUSY_MS IDLE_MS SECONDS
Spins for BUSY_MS, sleeps IDLE_MS, repeats for SECONDS. At a priority above a thread, it delays that
thread by up to BUSY_MS per cycle; a thread above it is not delayed.
"""
import sys
import time

busy, idle, secs = float(sys.argv[1]) / 1000.0, float(sys.argv[2]) / 1000.0, float(sys.argv[3])
end = time.monotonic() + secs
while time.monotonic() < end:
    t = time.monotonic()
    while time.monotonic() - t < busy:
        pass
    time.sleep(idle)
