#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Link-cut measurement on the client node (runs on QNX node A as root: it drives pfctl).
  cut.py RUNS NET PEER_IP PORT CUT_S FILE [idle]
For each run: wait for "state: up" in NET/.status; enable a pf ruleset that silently drops every TCP
packet arriving from PEER_IP:PORT (loaded before the run, so the cut is the `pfctl -e` call). Only
inbound packets are dropped: dropping outbound ones makes the local send() fail with EPERM, which
reports the cut at once and would not test the heartbeat verdict that a real cable cut needs. Poll
NET/.status every 5 ms until the state leaves "up" (down detection); during the cut one open+read of FILE (must fail fast and
explicitly); after CUT_S seconds `pfctl -d`, then open+read FILE every 10 ms until one succeeds (first
successful request). All times are CLOCK_MONOTONIC on this node, so the cut, the verdict and the
recovery use one clock. Times are measured from before the pfctl call (upper bounds); the pfctl call's
own duration is printed too. One raw line per run, then a summary. pf is always disabled at exit.
With "idle" no request is made: the recovery time is until .status says "up" again (reconnect by the
back-off schedule alone).
"""
import errno
import os
import subprocess
import sys
import time


def now_ms():
    return time.monotonic() * 1000.0


def state(net):
    try:
        with open(net + "/.status") as f:
            for line in f:
                if line.startswith("state: "):
                    return line[7:].strip()
    except OSError:
        return "?"
    return "?"


def field(net, name):
    try:
        with open(net + "/.status") as f:
            for line in f:
                if line.startswith(name + ": "):
                    return line[len(name) + 2:].strip()
    except OSError:
        pass
    return "?"


def try_read(path):
    t0 = now_ms()
    try:
        fd = os.open(path, os.O_RDONLY)
        try:
            os.read(fd, 64)
        finally:
            os.close(fd)
        return "ok", now_ms() - t0
    except OSError as e:
        return errno.errorcode.get(e.errno, str(e.errno)), now_ms() - t0


def pf(*args):
    subprocess.run(["pfctl", "-q"] + list(args), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)


def main():
    runs, net, ip, port, cut_s, path = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4], float(sys.argv[5]), sys.argv[6]
    idle = len(sys.argv) > 7 and sys.argv[7] == "idle"
    # Stateless: with "keep state" a connection opened during the cut gets a state entry, its replies
    # bypass the block rule, and the entry survives into the next run.
    rules = "block drop in quick proto tcp from %s port %s to any\npass in all no state\npass out all no state\n" % (ip, port)
    with open("/tmp/tether-cut.pf", "w") as f:
        f.write(rules)
    pf("-d")
    pf("-f", "/tmp/tether-cut.pf")  # exits 1 on this image (no /etc/pf.os) but loads the rules
    detect, recover = [], []
    try:
        for i in range(1, runs + 1):
            t = now_ms()
            while state(net) != "up" and now_ms() - t < 10000:
                time.sleep(0.05)
            if state(net) != "up":
                print("run=%d error=link not up before the cut" % i)
                continue
            time.sleep(1.0)  # steady state: heartbeats flowing
            pf("-F", "states")
            t_cut0 = now_ms()
            pf("-e")
            t_cut1 = now_ms()
            st = "up"
            while st == "up" and now_ms() - t_cut0 < 5000:
                time.sleep(0.005)
                st = state(net)
            t_down = now_ms()
            why = field(net, "last_error")
            during, during_ms = ("none", 0.0) if idle else try_read(path)
            time.sleep(max(0.0, cut_s - (now_ms() - t_cut0) / 1000.0))
            t_r0 = now_ms()
            pf("-d")
            t_r1 = now_ms()
            res, tries = "", 0
            while now_ms() - t_r0 < 10000:
                tries += 1
                if idle:
                    res = "ok" if state(net) == "up" else "down"
                else:
                    res, _ = try_read(path)
                if res == "ok":
                    break
                time.sleep(0.005 if idle else 0.01)
            t_ok = now_ms()
            d, r = t_down - t_cut0, t_ok - t_r0
            detect.append(d)
            recover.append(r)
            print("run=%d detect_ms=%.1f pfctl_e_ms=%.1f state=%s during_cut=%s in %.1f ms recover_ms=%.1f pfctl_d_ms=%.1f "
                  "tries=%d result=%s reason=%s" % (i, d, t_cut1 - t_cut0, st, during, during_ms, r, t_r1 - t_r0, tries, res, why))
            sys.stdout.flush()
    finally:
        pf("-d")
    if detect:
        print("summary runs=%d detect_ms min=%.1f max=%.1f mean=%.1f recover_ms min=%.1f max=%.1f mean=%.1f" % (
            len(detect), min(detect), max(detect), sum(detect) / len(detect), min(recover), max(recover), sum(recover) / len(recover)))


if __name__ == "__main__":
    main()
