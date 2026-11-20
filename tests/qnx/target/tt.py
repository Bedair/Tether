#!/usr/bin/env python3
"""Tether test helper, runs on a QNX node (python3 is on the quick-start image).
  tt.py par-open N PATH [read]  N threads open PATH at once (and read once); prints one line per result
                                kind: "<ERRNO or ok> count=<n> min_ms=<..> max_ms=<..>"
  tt.py hold-open N PATH        open PATH N times and keep the fds; prints how many opened and the errors
  tt.py time-open PATH          one open (+read); prints "<result> in <ms> ms"
"""
import errno
import os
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


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "par-open":
        par_open(int(sys.argv[2]), sys.argv[3], len(sys.argv) > 4)
    elif cmd == "hold-open":
        hold_open(int(sys.argv[2]), sys.argv[3])
    elif cmd == "time-open":
        r, ms = one(sys.argv[2], True)
        print("%s in %.1f ms" % (r, ms))
    else:
        sys.exit("unknown command")
