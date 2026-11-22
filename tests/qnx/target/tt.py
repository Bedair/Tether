#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Tether test helper, runs on a QNX node (python3 is on the quick-start image).
  tt.py par-open N PATH [read]  N threads open PATH at once (and read once); prints one line per result
                                kind: "<ERRNO or ok> count=<n> min_ms=<..> max_ms=<..>"
  tt.py par-read N PATH         open PATH N times one after the other, then N threads read once each at
                                the same moment (one held read per request); same output as par-open
  tt.py hold-open N PATH        open PATH N times and keep the fds; prints how many opened and the errors
  tt.py time-open PATH          one open (+read); prints "<result> in <ms> ms"
  tt.py hold-tcp N HOST PORT S  open N TCP connections that never start TLS, hold them S seconds; prints
                                how many the server closed within 1 s and how many it kept open
"""
import errno
import os
import select
import socket
import sys
import threading
import time


def one(path, do_read):
    t0 = time.monotonic()
    try:
        fd = os.open(path, os.O_RDONLY)
        try:
            if do_read:
                os.read(fd, 256)
        finally:
            os.close(fd)
        r = "ok"
    except OSError as e:
        r = errno.errorcode.get(e.errno, str(e.errno))
    return r, (time.monotonic() - t0) * 1000


def par_open(n, path, do_read):
    res = []
    lock = threading.Lock()

    def worker():
        r = one(path, do_read)
        with lock:
            res.append(r)

    ts = [threading.Thread(target=worker) for _ in range(n)]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    report(res)


def par_read(n, path):
    fds = [os.open(path, os.O_RDONLY) for _ in range(n)]
    res = []
    lock = threading.Lock()
    go = threading.Event()

    def worker(fd):
        go.wait()
        t0 = time.monotonic()
        try:
            os.read(fd, 256)
            r = "ok"
        except OSError as e:
            r = errno.errorcode.get(e.errno, str(e.errno))
        with lock:
            res.append((r, (time.monotonic() - t0) * 1000))

    ts = [threading.Thread(target=worker, args=(fd,)) for fd in fds]
    for t in ts:
        t.start()
    go.set()
    for t in ts:
        t.join()
    for fd in fds:
        os.close(fd)
    report(res)


def report(res):
    kinds = {}
    for r, ms in res:
        kinds.setdefault(r, []).append(ms)
    for k in sorted(kinds):
        v = kinds[k]
        print("%s count=%d min_ms=%.1f max_ms=%.1f" % (k, len(v), min(v), max(v)))


def hold_open(n, path):
    fds, errs = [], {}
    for _ in range(n):
        try:
            fds.append(os.open(path, os.O_RDONLY))
        except OSError as e:
            k = errno.errorcode.get(e.errno, str(e.errno))
            errs[k] = errs.get(k, 0) + 1
    print("opened=%d errors=%s" % (len(fds), ",".join("%s:%d" % kv for kv in sorted(errs.items())) or "none"))
    for fd in fds:
        os.close(fd)


def hold_tcp(n, host, port, secs):
    socks, failed = [], 0
    for _ in range(n):
        try:
            socks.append(socket.create_connection((host, port), timeout=2))
        except OSError:
            failed += 1
    time.sleep(1.0)
    closed = 0
    for s in socks:
        r, _, _ = select.select([s], [], [], 0)
        if r:
            try:
                if s.recv(1) == b"":
                    closed += 1
            except OSError:
                closed += 1
    print("connected=%d connect_failed=%d closed_by_server=%d kept_open=%d" % (len(socks), failed, closed, len(socks) - closed))
    sys.stdout.flush()
    time.sleep(max(0.0, secs - 1.0))
    for s in socks:
        s.close()


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "par-open":
        par_open(int(sys.argv[2]), sys.argv[3], len(sys.argv) > 4)
    elif cmd == "par-read":
        par_read(int(sys.argv[2]), sys.argv[3])
    elif cmd == "hold-open":
        hold_open(int(sys.argv[2]), sys.argv[3])
    elif cmd == "time-open":
        r, ms = one(sys.argv[2], True)
        print("%s in %.1f ms" % (r, ms))
    elif cmd == "hold-tcp":
        hold_tcp(int(sys.argv[2]), sys.argv[3], int(sys.argv[4]), float(sys.argv[5]))
    else:
        sys.exit("unknown command")
