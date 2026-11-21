# `tether` command line (on a QNX node)

All commands were run on QNX 8.0 in `tests/qnx/M6.1.sh` (`evidence/M6.1/`), `tests/qnx/M4.1.sh` (keygen)
and `tests/qnx/M4.3.sh` (audit). Exit status: 0 ok, 1 error (with a `fix:` hint), 2 usage.

| Command | What it does |
|---|---|
| `tether status [node]` | One line per peer: state, time in that state, heartbeat RTT, link losses, requests in flight, requests waiting for the window, last error. With a node: its whole `/net/<node>/.status`. |
| `tether ls <node>` | The exports of `<node>` this node may use, with their type, mode and owner (operations allowed are in the exporter's policy). |
| `tether ping <node> [n]` | `n` (default 4) stat requests through Tether, 200 ms apart, with each round trip time and min/avg/max. |
| `tether keygen <node> <dir> [days]` | New Ed25519 key (`node.key`, mode 0600, never overwritten) and self-signed certificate (`node.crt`, CN = node, valid from 24 h ago); prints the fingerprint for the other nodes' policies. |
| `tether fingerprint <cert>` | SHA-256 fingerprint of a certificate, in policy format. |
| `tether check-policy <file>` | Validate a policy; on error one line with file, line, problem and fix. |
| `tether audit [-c policy] [--tail N] [--denied] [--peer NAME] [--follow]` | Show the audit file named in the policy (needs root or the tetherd user). |

Every command uses ordinary file calls on `/net`, like any unchanged program; none needs special rights
except `audit` (reads a 0640 file) and `keygen` into a protected folder.
