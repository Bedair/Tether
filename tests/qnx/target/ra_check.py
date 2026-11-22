#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Read checks for M9.2 (read-ahead), run on a QNX node against a local path or a /net path.

  ra_check.py seq BS PATH          read PATH to the end in BS-byte reads; print sha256, size and the number
                                   of short reads before the end (a regular file must give none)
  ra_check.py ranges SEED N PATH   N random (lseek SET/CUR/END, read) steps from SEED; print one sha256 of
                                   every position and byte read, so the same SEED on B's local file and on
                                   A's /net path must print the same line
  ra_check.py device N PATH        N times: open the device, read up to 4096 bytes twice, close. A device that
                                   gives one "... seq=K ..." line per open (then end of file, like the demo
                                   sensor) must give consecutive seq values and an empty second read
  ra_check.py grow PATH SECONDS    read PATH to the end, wait SECONDS (B appends meanwhile), read on with the
                                   same handle; print the bytes read before and after
  ra_check.py hold PATH SECONDS    read 2 x 64 KiB, create /tmp/ra_check.ready, wait SECONDS (B restarts
                                   meanwhile), read again; print "ok" or the errno name
"""
import errno
import hashlib
import os
import random
import re
import sys
import time


def read_full(fd, n):
    """One read() call: what a program gets (no retry)."""
    return os.read(fd, n)


def seq(bs, path):
    fd = os.open(path, os.O_RDONLY)
    size = os.fstat(fd).st_size
    h = hashlib.sha256()
    got = short = 0
    while True:
        b = read_full(fd, bs)
        if not b:
            break
        if len(b) < bs and got + len(b) < size:
            short += 1
        h.update(b)
        got += len(b)
    os.close(fd)
    print(f"seq bs={bs} bytes={got} short_reads_before_end={short} sha256={h.hexdigest()}")


def ranges(seed, n, path):
    rnd = random.Random(seed)
    fd = os.open(path, os.O_RDONLY)
    size = os.fstat(fd).st_size
    h = hashlib.sha256()
    for _ in range(n):
        how = rnd.choice(("set", "set", "cur", "end", "none"))
        if how == "set":
            pos = os.lseek(fd, rnd.randrange(0, size + 1), os.SEEK_SET)
        elif how == "cur":
            pos = os.lseek(fd, rnd.randrange(-min(4096, os.lseek(fd, 0, os.SEEK_CUR)), 70000), os.SEEK_CUR)
        elif how == "end":
            pos = os.lseek(fd, -rnd.randrange(0, min(size, 200000) + 1), os.SEEK_END)
        else:
            pos = os.lseek(fd, 0, os.SEEK_CUR)
        b = read_full(fd, rnd.choice((1, 100, 4096, 5000, 65536)))  # /net caps a read at 64 KiB
        h.update(f"{pos}:{len(b)}:".encode())
        h.update(b)
    os.close(fd)
    print(f"ranges seed={seed} n={n} sha256={h.hexdigest()}")


def device(n, path):
    seqs = []
    extra = 0
    for _ in range(n):
        fd = os.open(path, os.O_RDONLY)
        m = re.search(rb"seq=(\d+)", read_full(fd, 4096))
        seqs.append(int(m.group(1)) if m else -1)
        extra += len(read_full(fd, 4096))
        os.close(fd)
    ok = all(b == a + 1 for a, b in zip(seqs, seqs[1:])) and seqs[0] > 0
    print(f"device opens={n} seqs={','.join(map(str, seqs))} consecutive={'yes' if ok else 'no'} "
          f"bytes_after_first_read={extra}")


def grow(path, secs):
    fd = os.open(path, os.O_RDONLY)
    before = after = 0
    while True:
        b = read_full(fd, 65536)
        if not b:
            break
        before += len(b)
    print(f"grow before={before}", flush=True)
    time.sleep(secs)
    while True:
        b = read_full(fd, 65536)
        if not b:
            break
        after += len(b)
    os.close(fd)
    print(f"grow after={after}")


def hold(path, secs):
    fd = os.open(path, os.O_RDONLY)
    os.read(fd, 65536)
    os.read(fd, 65536)
    open("/tmp/ra_check.ready", "w").close()
    time.sleep(secs)
    try:
        os.read(fd, 65536)
        print("read after wait: ok")
    except OSError as e:
        print(f"read after wait: {errno.errorcode.get(e.errno, e.errno)}")
    os.close(fd)


def main(a):
    if len(a) == 3 and a[0] == "seq":
        seq(int(a[1]), a[2])
    elif len(a) == 4 and a[0] == "ranges":
        ranges(int(a[1]), int(a[2]), a[3])
    elif len(a) == 3 and a[0] == "device":
        device(int(a[1]), a[2])
    elif len(a) == 3 and a[0] == "grow":
        grow(a[1], float(a[2]))
    elif len(a) == 3 and a[0] == "hold":
        hold(a[1], float(a[2]))
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
