# SPDX-License-Identifier: Apache-2.0
# M0 spike helper, runs on a QNX target: time file operations through the proxy and report errno names.
#   timed.py open-read PATH            one open + read + close
#   timed.py hold PATH SECONDS         open once, then read every 0.5 s for SECONDS (stale-handle behaviour)
import errno, os, sys, time

def one(path):
    t0 = time.monotonic()
    try:
        fd = os.open(path, os.O_RDONLY)
        try:
            n = len(os.read(fd, 256))
        finally:
            os.close(fd)
        res = "ok (%d bytes)" % n
    except OSError as e:
        res = "%s (%s)" % (errno.errorcode.get(e.errno, e.errno), e.strerror)
    return res, (time.monotonic() - t0) * 1000

if sys.argv[1] == "open-read":
    r, ms = one(sys.argv[2])
    print("open-read %s: %s in %.1f ms" % (sys.argv[2], r, ms))
elif sys.argv[1] == "hold":
    fd = os.open(sys.argv[2], os.O_RDONLY)
    end = time.monotonic() + float(sys.argv[3])
    last = None
    while time.monotonic() < end:
        t0 = time.monotonic()
        try:
            os.lseek(fd, 0, os.SEEK_SET)
            r = "ok"
            os.read(fd, 64)
        except OSError as e:
            r = errno.errorcode.get(e.errno, str(e.errno))
        ms = (time.monotonic() - t0) * 1000
        if r != last or ms > 100:
            print("t=%.1fs held fd read: %s (%.1f ms)" % (time.monotonic() - end + float(sys.argv[3]), r, ms), flush=True)
            last = r
        time.sleep(0.5)
    os.close(fd)
