# M0.6 notes

- First run (2026-11-20, about 19:39 local) of `spike/tests/m06_host.sh` failed checks 1-3: the client on A
  reported "peer certificate not yet valid" for B's certificate, which B had created seconds earlier. Cause:
  the two VMs run no NTP and their clocks differ (A about 3 s and B about 17 s ahead of the host, measured
  right after the failure), so B's `notBefore` was in A's future. The certificates became valid a few seconds
  later and the unchanged script passed (output.txt). Check 4 (TLS 1.2 refused) passed in both runs.
- Consequence for M4: `tether keygen` backdates `notBefore` (decision logged in docs/DECISIONS.md), and the
  README tells users to run NTP or tolerate skew. The verifier keeps checking validity dates.
- TLS 1.3 detail: a client whose certificate is refused completes `SSL_connect()` and only sees the server's
  `bad certificate` alert on its first read. tetherd must treat a link as up only after an authenticated
  HELLO reply, never after the handshake call alone.
- Private keys were created on each node with the target's `openssl req -newkey ed25519` in
  `~/tether-keys` (mode 0600) and never copied off the node. Only fingerprints appear here.
