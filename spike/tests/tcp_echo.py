# SPDX-License-Identifier: Apache-2.0
# M0.4: minimal TCP reachability check. "server PORT" echoes one line; "client HOST PORT" sends one and times it.
import socket, sys, time
if sys.argv[1] == "server":
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", int(sys.argv[2]))); s.listen(1); s.settimeout(30)
    c, a = s.accept(); data = c.recv(256); c.sendall(b"echo from " + socket.gethostname().encode() + b": " + data); c.close()
    print("served", a[0])
else:
    t0 = time.monotonic(); c = socket.create_connection((sys.argv[2], int(sys.argv[3])), timeout=5)
    c.sendall(b"hello from " + socket.gethostname().encode() + b"\n"); r = c.recv(256)
    print(r.decode().strip(), "| round trip incl. connect: %.2f ms" % ((time.monotonic() - t0) * 1000))
