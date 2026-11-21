#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Host dashboard for Tether: reads /net/*/.status on QNX nodes over SSH and shows one line per link.

  tools/host/tether_dash.py [--once] [--interval S] [--key FILE] [--user USER] NODE_IP [NODE_IP ...]

Without NODE_IP it uses logs/ip_a and logs/ip_b (written by scripts/nodes_up.sh). Each refresh runs one
`ssh` per node (BatchMode, 5 s connect timeout), so it needs nothing on the nodes except the shell and
Tether's .status files. --once prints a single table and exits 0 if every node answered, 1 otherwise.
Ctrl-C stops the live view.
"""
import argparse
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FIELDS = ["state", "state_for_ms", "rtt_us", "link_losses", "connect_failures", "in_flight", "window", "last_error"]
SCRIPT = 'for s in /net/*/.status; do [ -r "$s" ] || continue; echo "== $s"; cat "$s"; done; echo "== end"'


def parse(text):
    """Split the remote output into {peer: {key: value}}."""
    peers, cur = {}, None
    for line in text.splitlines():
        if line.startswith("== "):
            name = line[3:].strip()
            cur = None if name == "end" else name.split("/")[2]
            if cur is not None:
                peers[cur] = {}
            continue
        if cur is not None and ": " in line:
            k, v = line.split(": ", 1)
            peers[cur][k] = v
    return peers


def fetch(ip, args):
    cmd = ["ssh", "-i", os.path.expanduser(args.key), "-o", "BatchMode=yes", "-o", "ConnectTimeout=5",
           "-o", "UserKnownHostsFile=" + os.path.expanduser("~/.ssh/known_hosts_qnxqemu"), "%s@%s" % (args.user, ip), SCRIPT]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=15, check=False)
    except subprocess.TimeoutExpired:
        return None, "ssh timed out"
    if r.returncode != 0:
        return None, (r.stderr.strip().splitlines() or ["ssh exit %d" % r.returncode])[-1]
    return parse(r.stdout), None


def avg_rtt(v):
    for part in v.split():
        if part.startswith("avg="):
            return part[4:]
    return "-"


def table(nodes, args):
    ok = True
    rows = [("NODE", "PEER", "STATE", "FOR_MS", "RTT_US", "LOSSES", "IN_FLIGHT", "LAST_ERROR")]
    for ip in nodes:
        peers, err = fetch(ip, args)
        if peers is None:
            ok = False
            rows.append((ip, "-", "unreachable", "-", "-", "-", "-", err))
            continue
        if not peers:
            rows.append((ip, "-", "no proxy", "-", "-", "-", "-", "no /net/*/.status (tetherd not running as a proxy)"))
        for peer, f in sorted(peers.items()):
            rows.append((ip, peer, f.get("state", "?"), f.get("state_for_ms", "-"), avg_rtt(f.get("rtt_us", "")),
                         f.get("link_losses", "-"), f.get("in_flight", "-"), f.get("last_error", "-")))
    widths = [max(len(r[i]) for r in rows) for i in range(7)]
    out = []
    for r in rows:
        out.append("  ".join(r[i].ljust(widths[i]) for i in range(7)) + "  " + r[7])
    return "\n".join(out), ok


def main():
    ap = argparse.ArgumentParser(description="Tether link status of QNX nodes, over SSH.")
    ap.add_argument("nodes", nargs="*", help="node addresses (default: logs/ip_a, logs/ip_b)")
    ap.add_argument("--once", action="store_true", help="print one table and exit")
    ap.add_argument("--interval", type=float, default=1.0, help="refresh period in seconds (default 1)")
    ap.add_argument("--key", default="~/.ssh/qnx_qemu_ed25519", help="SSH private key")
    ap.add_argument("--user", default="qnxuser", help="SSH user on the nodes")
    args = ap.parse_args()
    nodes = args.nodes
    if not nodes:
        for n in ("ip_a", "ip_b"):
            p = os.path.join(ROOT, "logs", n)
            if os.path.exists(p):
                nodes.append(open(p).read().strip())
    if not nodes:
        sys.exit("tether_dash: no node addresses. fix: pass them, or run scripts/nodes_up.sh to write logs/ip_a and logs/ip_b")
    if args.interval < 0.2 or args.interval > 3600:
        sys.exit("tether_dash: --interval must be 0.2..3600 s")
    if args.once:
        text, ok = table(nodes, args)
        print(text)
        return 0 if ok else 1
    try:
        while True:
            text, _ = table(nodes, args)
            sys.stdout.write("\x1b[H\x1b[2J" + time.strftime("%H:%M:%S") + "  Tether links (Ctrl-C to stop)\n\n" + text + "\n")
            sys.stdout.flush()
            time.sleep(args.interval)
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    sys.exit(main())
