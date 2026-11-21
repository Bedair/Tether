# Tether policy file

Each node has one policy file (default `/etc/tether/policy.yaml`; the QEMU demo uses
`/data/home/qnxuser/tether/etc/policy.yaml`). It says who this node is, which peers it talks to, and
what each peer may do here. **Nothing is exported unless it is listed.** Check a file with:

```sh
tether check-policy /etc/tether/policy.yaml
```

It prints what the policy allows, or one error with the line number and how to fix it. Parser and
validator: `src/tetherd/policy.c`. Examples: `config/policy-node-a.yaml` (client node) and
`config/policy-node-b.yaml` (exporting node). Invalid examples with their expected errors:
`tests/policy/invalid`.

## Format

A strict subset of YAML: `key: value` mappings, `- item` lists, one-line `[a, b]` lists and
`{key: value}` mappings, plain, `'single'` or `"double"` quoted values, `#` comments. Indent with spaces
only. Unknown settings, duplicate keys and tabs are errors, so a typo can never silently weaken a policy.

## Settings

| Setting | Required | Meaning |
|---|---|---|
| `node` | yes | This node's name (1-63 of `A-Z a-z 0-9 - _ .`). Peers see it in logs only. |
| `listen` | to export | `host:port` to accept peers on, e.g. `0.0.0.0:7755`. Required when `exports` is not empty. |
| `identity` | yes | `{ cert: <path>, key: <path> }`: this node's certificate and private key (`tether keygen` writes them). |
| `peers` | no | Mapping from peer node name to its settings (below). At most 16. |
| `exports` | no | List of exported paths (below). At most 64. |
| `limits` | no | Per-peer limits (below). |
| `heartbeat` | no | `{ interval_ms: 200, misses: 3 }`: PING interval (20-10000) and missed heartbeats before the link is declared down (1-20). |
| `audit` | no | `{ file: <path> }`: audit log file (every request: time, peer, path, operation, result, duration). On QNX every record also goes to slog2 (buffer set `tetherd`, buffer `audit`; denials at WARNING): `slog2info -b tetherd`. Read the file with `tether audit [-c policy] [--tail N] [--denied] [--peer NAME] [--follow]`. |

### Peers

| Setting | Meaning |
|---|---|
| `cert_fingerprint` | Required. SHA-256 fingerprint of the peer's certificate: `"sha256:<64 hex>"` or the colon form that `openssl x509 -fingerprint -sha256` prints. This is the peer's identity; the name the peer claims is never trusted. Two peers cannot share a certificate. |
| `address` | This node **uses** the peer: `host:port` to connect to. The peer's exports appear under `/net/<peer name>`. |
| `map_user` | The peer **uses** this node: the local user its requests run as. Must not be `root` or uid 0 (root is never forwarded). The normal file permissions of that user apply on top of the policy. |
| `timeout_ms` | Default deadline of a request to this peer (10-60000, default 2000). |
| `max_inflight` | Proxy role (needs `address`): requests sent to this peer at once (1-256, default 16). More wait on this node, in order, within their deadline (a non-blocking open gets `EAGAIN`), so applications never see the peer's `max_inflight_per_peer` refusal. Set it at or below the exporter's `max_inflight_per_peer`. |

A peer needs `address`, `map_user`, or both.

### Exports

| Setting | Meaning |
|---|---|
| `path` | Required. Exported path: a device (`/dev/demo_sensor`) or a folder (`/data/share`, which also exports everything below it). Clean absolute path; `/` itself cannot be exported. |
| `ops` | Required. Allowed operations: `open`, `read`, `write`, `lseek`, `devctl`, `stat`, `readdir`. `close` is always allowed on a handle the peer opened. `read`, `write`, `lseek`, `devctl` and `readdir` need `open`. Waiting for readiness (`select`, `poll`, `ionotify`) needs `read` for input and `write` for output. |
| `devctl_allow` | Required with `devctl`, and must not be empty. Allowed devctl commands: numbers (`0x40100562`) or known names (`DCMD_DEMO_GET_STATS`, `DCMD_DEMO_SET_RATE`, `DCMD_DEMO_RESET`, `DCMD_DEMO_CALIBRATE`). Any other command is refused. |
| `peers` | Required. Peers that may use this export; each must be defined under `peers` with a `map_user`. |
| `timeout_ms` | Deadline for requests on this export (10-60000, default 2000). |
| `reopen` | `never` (default): a handle that was open when the link dropped stays failed (`ENOTCONN`). `stateless`: it may be reopened after reconnecting (only for devices without per-open state). |
| `priority` | `[min, max]` (1-255, default `[10, 10]`): requests are served at the client thread's priority, clamped to this range. |

When a path matches more than one export, the longest export path wins. `/dev/ser1` never matches
`/dev/ser10`.

### Limits (per peer)

| Setting | Range | Default |
|---|---|---|
| `max_open_per_peer` | 1-1024 | 32 |
| `max_inflight_per_peer` | 1-256 | 16 |
| `max_msg_bytes` | 4096-65600 | 65600 (64 KiB of data plus the request header) |
| `rate_per_s` | 1-1000000 | 2000 |
