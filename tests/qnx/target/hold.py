#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Hold remote handles open across failures (runs on QNX node A).
  hold.py SECONDS PATH...
Opens every PATH once, then one thread per handle reads it every 100 ms for SECONDS and prints a line
whenever the result changes: "t_ms=<since start> path=<PATH> result=<ok or errno name>". At the end:
"final path=<PATH> sequence=<results in order, repeats collapsed> errors=<n>". Used to check that a
stateful handle fails with ENOTCONN after a link loss and stays failed, and that a handle on a
`reopen: stateless` export works again after the reconnect.
"""
import errno
import os
import sys
import threading
import time

lock = threading.Lock()
t0 = time.monotonic()


def watch(path, fd, secs, out):
    last, seq, errs = None, [], 0
    while time.monotonic() - t0 < secs:
        try:
            os.read(fd, 64)
            r = "ok"
        except OSError as e:
            r = errno.errorcode.get(e.errno, str(e.errno))
            errs += 1
        if r != last:
            with lock:
                print("t_ms=%d path=%s result=%s" % ((time.monotonic() - t0) * 1000, path, r))
                sys.stdout.flush()
            seq.append(r)
            last = r
        time.sleep(0.1)
    out[path] = (seq, errs)


def main():
    secs = float(sys.argv[1])
    fds = {p: os.open(p, os.O_RDONLY) for p in sys.argv[2:]}
    out = {}
    ts = [threading.Thread(target=watch, args=(p, fd, secs, out)) for p, fd in fds.items()]
    for t in ts:
        t.start()
    for t in ts:
        t.join()
    for p, fd in fds.items():
        seq, errs = out[p]
        print("final path=%s sequence=%s errors=%d" % (p, ",".join(seq), errs))
        try:
            os.close(fd)
        except OSError as e:
            print("close path=%s result=%s" % (p, errno.errorcode.get(e.errno, str(e.errno))))


if __name__ == "__main__":
    main()
