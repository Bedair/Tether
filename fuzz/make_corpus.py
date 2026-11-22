#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write the seed corpus for fuzz/fuzz_proto.c: one valid example of every message and reply layout.
Usage: python3 -I fuzz/make_corpus.py fuzz/corpus/proto"""
import os
import struct
import sys

out = sys.argv[1]
os.makedirs(out, exist_ok=True)


def frame(t, payload, mid=1, deadline=2000, flags=0, prio=0):
    return struct.pack(">IBBBBIII", 0x54455448, 1, t, flags, prio, mid, deadline, len(payload)) + payload


def path(p):
    b = p.encode()
    return struct.pack(">H", len(b)) + b


def io(handle, op, whence=0, count=0, offset=0, data=b""):
    return struct.pack(">IBBHIqI", handle, op, whence, 0, count, offset, len(data)) + data


seeds = {
    "hello": frame(1, struct.pack(">HH", 1, 1) + path("qnxa")),
    "open_ro": frame(2, struct.pack(">II", 0, 0) + path("/dev/demo_sensor")),
    "open_creat": frame(2, struct.pack(">II", 2 | 0x100 | 0x200, 0o644) + path("/data/x")),
    "io_read": frame(3, io(1, 1, count=4096)),
    "io_write": frame(3, io(1, 2, data=b"hello")),
    "io_lseek": frame(3, io(1, 3, whence=1, offset=-5)),
    "io_fstat": frame(3, io(1, 4)),
    "io_readdir": frame(3, io(1, 5, count=65536)),
    "io_statpath": frame(3, io(0, 6, data=b"/dev/zero")),
    "io_pread": frame(3, io(1, 8, count=65536, offset=131072)),
    "devctl": frame(4, struct.pack(">IIII", 1, 0xC0040501, 64, 4) + b"\x01\x02\x03\x04"),
    "close": frame(5, struct.pack(">I", 1)),
    "cancel": frame(6, struct.pack(">I", 7)),
    "error": frame(8, struct.pack(">iH", 13, 6) + b"denied"),
    "ping": frame(9, struct.pack(">Q", 123456789)),
    "pong": frame(10, struct.pack(">Q", 123456789)),
}
for name, b in seeds.items():
    with open(os.path.join(out, name), "wb") as f:
        f.write(b"\x00" + b)

stat = struct.pack(">IIIIQQQQQIqqqIII", 0o20666, 0, 0, 1, 0, 5, 1, 0x106, 0, 512, 1, 2, 3, 0, 0, 0)
dirents = struct.pack(">QH", 1, 4) + b"zero" + struct.pack(">QH", 2, 4) + b"null"
replies = [
    (0, struct.pack(">i", 1) + path("qnxb")),
    (1, struct.pack(">iI", 3, 9)),
    (1, struct.pack(">i", -110)),
    (2, struct.pack(">i", 0)),
    (3, struct.pack(">iiI", 0, 7, 3) + b"abc"),
    (4, struct.pack(">iI", 5, 5) + b"12345"),
    (5, struct.pack(">i", 5)),
    (6, struct.pack(">iq", 0, 77)),
    (7, struct.pack(">i", 0) + stat),
    (8, struct.pack(">iI", 2, len(dirents)) + dirents),
    (9, struct.pack(">i", 0) + stat),
    (11, struct.pack(">iI", 3, 3) + b"xyz"),
]
for i, (kind, b) in enumerate(replies):
    with open(os.path.join(out, "reply_%02d" % i), "wb") as f:
        f.write(b"\x01" + bytes([kind]) + b)
print("wrote %d seeds to %s" % (len(seeds) + len(replies), out))
