#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check that the two QEMU nodes' clocks run at the same speed.

  python3 -I scripts/check_clock_rate.py IP_A IP_B [--measure S]

Why (AUDIT.1): QNX's startup measures the cycle-counter (TSC) frequency at boot against a timer that QEMU
emulates on the host's CLOCK_MONOTONIC, and on this WSL host that clock is slewed to about 0.91-0.94 of
CLOCK_MONOTONIC_RAW, varying from second to second (WSL then steps the wall clock forward to Windows time).
So each guest's boot calibration (syspage qtime CPS) inherits the host's slew at that moment: after one
cold boot A measured 3216.4 MHz and B 3067.2 MHz for the same 2894.6 MHz TSC, A's clock ran 4.9 % slower
than B's, and a 2 s deadline kept on B looked like 1.91 s on A.

Check (exit 1 if it fails): the nodes' CPS agree within 1 %. Cross-node deadlines and timings depend on
this. The line names the node to reboot: the one whose CPS is further from the host TSC frequency.
Reported, not checked: each node's speed against real time, host TSC MHz / CPS (guests share the host TSC
under KVM). It has been 0.90-0.95 here, so QEMU times are in a guest time that runs a few % slow; they are
labelled "QEMU, not representative" anyway.
--measure S: also measure each node's time.monotonic() against the host's CLOCK_MONOTONIC_RAW over S
seconds (shortest of 3 ssh calls per sample; the bound is printed), to confirm the model.
Exit 2 if a node cannot be read.
"""
import argparse
import os
import re
import subprocess
import sys
import time

SSH = ["ssh", "-i", os.path.expanduser("~/.ssh/qnx_qemu_ed25519"),
       "-o", "UserKnownHostsFile=" + os.path.expanduser("~/.ssh/known_hosts_qnxqemu"),
       "-o", "ConnectTimeout=5", "-o", "BatchMode=yes"]
NODE_TIME = 'python3 -c "import time;print(\\"%.4f\\" % time.monotonic())"'


def ssh(ip, cmd):
    try:
        return subprocess.run(SSH + ["qnxuser@" + ip, cmd], capture_output=True, text=True, timeout=20).stdout
    except subprocess.TimeoutExpired:
        return ""


def cps_mhz(ip):
    m = re.search(r"CPS:([0-9a-fA-F]+)", ssh(ip, "pidin syspage=qtime"))
    return int(m.group(1), 16) / 1e6 if m else None


def host_tsc_mhz():
    with open("/proc/cpuinfo") as f:
        for line in f:
            if line.startswith("cpu MHz"):
                return float(line.split(":")[1])
    return None


def sample(ip):
    """(host_mid, node, half_window) from the shortest of 3 ssh calls, host on CLOCK_MONOTONIC_RAW."""
    best = None
    for _ in range(3):
        h0 = time.clock_gettime(time.CLOCK_MONOTONIC_RAW)
        out = ssh(ip, NODE_TIME).strip()
        h1 = time.clock_gettime(time.CLOCK_MONOTONIC_RAW)
        try:
            node = float(out)
        except ValueError:
            continue
        if best is None or (h1 - h0) / 2 < best[2]:
            best = ((h0 + h1) / 2, node, (h1 - h0) / 2)
    return best


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ips", nargs=2)
    ap.add_argument("--measure", type=float, default=0.0)
    a = ap.parse_args()
    tsc = host_tsc_mhz()
    cps = {ip: cps_mhz(ip) for ip in a.ips}
    bad = [ip for ip, v in cps.items() if v is None]
    if bad or not tsc:
        print("clock-rate: cannot read pidin syspage=qtime on %s or cpu MHz on the host" % bad)
        return 2
    for ip in a.ips:
        print("clock-rate: %s boot calibration %.1f MHz, host TSC %.1f MHz: about %.3f of real time" % (
            ip, cps[ip], tsc, tsc / cps[ip]))
    if a.measure > 0:
        first = [sample(ip) for ip in a.ips]
        time.sleep(a.measure)
        last = [sample(ip) for ip in a.ips]
        for ip, s0, s1 in zip(a.ips, first, last):
            if s0 is None or s1 is None:
                print("clock-rate: cannot read the clock of %s over ssh" % ip)
                return 2
            host = s1[0] - s0[0]
            print("clock-rate: %s measured %.4f of the host's CLOCK_MONOTONIC_RAW (+-%.4f over %.1f s)" % (
                ip, (s1[1] - s0[1]) / host, (s0[2] + s1[2]) / host, host))
    lo, hi = min(cps.values()), max(cps.values())
    if hi / lo <= 1.01:
        print("clock-rate: OK the nodes' boot calibrations agree within %.2f %% (limit 1 %%)" % ((hi / lo - 1) * 100))
        return 0
    odd = max(a.ips, key=lambda i: abs(cps[i] - tsc))
    print("clock-rate: FAIL the nodes' boot calibrations differ by %.2f %% (limit 1 %%): cross-node timings are wrong;"
          " reboot %s (further from the host TSC)" % ((hi / lo - 1) * 100, odd))
    return 1


if __name__ == "__main__":
    sys.exit(main())
