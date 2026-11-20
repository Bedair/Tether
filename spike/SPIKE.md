# M0 feasibility spike

Purpose: prove the three things Tether cannot live without, in as little code as possible, before building
the product. Keep the spike code small and separate from `src/`. It stays in the repo as a record.

## Questions and pass criteria

| Question | Pass when |
|---|---|
| Can a resource manager attached with the directory flag at `/net/local` forward opens below it? | `ls /net/local/dev` lists the target's `/dev`; `head -c 16 /net/local/dev/zero` returns 16 zero bytes |
| Can it hold a request and reply later from a worker thread? | 20 concurrent `cat` clients through the proxy all complete; a slow request does not block a fast one |
| Are client timeouts and signals handled? | A client with a 500 ms timeout on a held request returns `ETIMEDOUT` (or `EINTR`) within 600 ms, and the proxy then serves new requests |
| Does devctl forwarding work with real message lengths? | A devctl to a demo device returns the expected data through the proxy |
| Do combined messages work? | `ls -l /net/local/dev/zero` (open + stat) prints the same as `ls -l /dev/zero` |
| Does it work across two nodes over TCP? | Node A reads a device on node B; cutting the link returns an error within the deadline |
| Is TLS 1.3 available? | A mutual-auth TLS 1.3 handshake between A and B succeeds with the SDK's OpenSSL |
| Can the exporter drop privileges per peer? | The worker runs as an unprivileged user and a root-only device is refused |

## Notes for the implementer

- Start from the QNX 8.0 resource manager documentation and examples. Check every API name against the
  8.0 docs: `resmgr_attach` with `_RESMGR_FLAG_DIR`, `_RESMGR_NOREPLY` with `MsgReply`/`MsgError`,
  the unblock handlers with the `_NTO_MI_UNBLOCK_REQ` check, `iofunc_*` defaults, `resmgr_msgread`.
- Running a resource manager needs the path-space ability; M0.1 finds how to get it on the image.
- Save every command and its output in `evidence/M0.x/`. Write `docs/M0_RESULT.md` at the end.
- Timebox: if the spike is not working after two serious attempts per item, record it in BLOCKERS.md
  and stop; the human decides between fixing and the fallback idea (Knot).

## Result and files (2026-11-20)

Result: **GO**, see `docs/M0_RESULT.md`. Build: `source ~/qnx800/qnxsdp-env.sh && make -C spike`.

| File | Role |
|---|---|
| `proxy.c` | forwarding resource manager. PLAN.md calls it `loopback_proxy.c`; one program serves both `-L` (loopback, M0.2/M0.3) and `-R host:port` (remote, M0.5) |
| `backend_local.c`, `backend_tcp.c`, `wire.h` | request execution on this node / forwarding over TCP; spike-only wire format |
| `exporter.c` | TCP server on node B, one worker process per connection, optional uid drop (M0.5, M0.7) |
| `demo_dev.c`, `demo.h`, `demo_client.c` | demo device (`/dev/spike_demo`) and test client |
| `ability_probe.c`, `readdir_probe.c`, `tls_probe.c` | M0.1 probe, readdir behaviour probe, M0.6 TLS probe |
| `tests/m02_target.sh`, `tests/m03_target.sh` | run on target A |
| `tests/m05_host.sh`, `tests/m06_host.sh`, `tests/m07_host.sh` | run on the host, drive both nodes |

Scripts: `scripts/spike_deploy.sh [ip]`, `scripts/spike_start_a.sh`, `scripts/qemu_b.sh`, `scripts/qnxenv.sh`,
`scripts/evrun.sh` (records commands and output into `evidence/`).
