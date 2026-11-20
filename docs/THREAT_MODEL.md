# Threat model and the lessons from Qnet

QNX did not publish why Qnet was removed. A QNX staff member wrote that the QNX 8.0 chief architect decided the
cons outweighed the pros. The table lists Qnet's documented weaknesses and how Tether answers each. Every row
must be backed by a test in `tests/` and cited in `docs/SOURCES.md`.

| # | Qnet weakness | Evidence | Tether answer | Proof (test) |
|---|---|---|---|---|
| 1 | No authentication beyond the sender's user ID; packets have no integrity check, so IDs can be forged; one compromised node reaches all nodes. CVE-2017-3891 bypassed file permissions. | QNX Qnet security docs; CVE-2017-3891 write-up; Recon 2018 | TLS 1.3 with mutual authentication and pinned certificates. Identity = authenticated node. Exporter maps each peer to an unprivileged local user; root never forwarded. Deny-by-default export and devctl allowlists. | Forged-identity test, unknown-certificate test, denied-path and denied-devctl tests, root-mapping test |
| 2 | Lived inside the removed `io-pkt` network stack. | QNX 8.0 discontinuation notice | Pure user-space process over ordinary sockets; restartable without affecting the system. | Kill and restart `tetherd` while other processes keep running |
| 3 | Remote node IDs built into kernel message passing. | Qnet architecture docs | No kernel involvement; path-level proxy only. | Design review; works on the stock QNX 8.0 image |
| 4 | Leaky transparency: connect to a dead node succeeds; event delivery can't report failure; replies and reads block over the network; partial large messages; reports of replies blocked forever; slow failover. | QNX networked message-passing guide; OpenQNX threads | Deadline on every request; explicit errors (`ETIMEDOUT`, `EHOSTDOWN`, `ENOTCONN`); dead peers detected at open; heartbeats with a measured detection time; client unblocks honoured; no remote events in v1; stale handles fail cleanly. | Link-cut test, peer-kill test, client-timeout and signal tests, detection-time benchmark |
| 5 | Broadcast discovery advertises every node. | Qnet architecture docs | Static peers; no broadcast. | Packet capture shows no broadcast |
| 6 | Maintenance cost and declining need. | Forum posts; QNX's own move to MQTT/DDS for data distribution | Small codebase, versioned protocol spec, fuzzing and CI. Positioned for device and service access, complementary to DDS/MQTT. | Fuzzing results, test coverage report |

## Attacker model

- Network attacker: can read, modify, replay and inject packets. Defence: TLS 1.3, replay protection from TLS,
  strict framing.
- Malicious or compromised peer with a valid certificate: can send any well-formed request. Defence: per-peer
  allowlists, unprivileged mapped user, limits on open handles, in-flight requests, message size and rate;
  audit log; fuzzed decoder.
- Local unprivileged process on the client node: can open `/net/...` paths. Defence: the proxy's path
  permissions follow local rules; document how to restrict who may use each peer.
- Out of scope: physical attacks, a compromised kernel, side channels.
