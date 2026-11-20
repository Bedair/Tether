# Tether wire protocol

Status: placeholder created in M1. The full format (header layout, message types, payloads, limits,
error codes) is written with the encoder and decoder in M2, together with unit tests and a fuzzer.

The M0 spike used an unversioned, host-byte-order format (`spike/wire.h`); it is not compatible with
the v1 protocol and is kept only for the record.

## Error semantics seen by applications (decided after M0.3)

| Situation | errno |
|---|---|
| Tether's per-request deadline expired | `ETIMEDOUT` |
| The client unblocked itself (its own `TimerTimeout()` or a signal) | `EINTR` |
| Link lost while a handle is open | `ENOTCONN` (until the fd is closed) |
| Peer unreachable at open | `EHOSTDOWN` |
| Operation not supported over Tether | `ENOSYS` |
| devctl payload over 16 KB | `E2BIG` |
| Non-blocking open while the link is not up | `EAGAIN` |
