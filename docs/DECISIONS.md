# Design decisions

Format: date, decision, reason, alternatives considered.

- 2026-11-19: Project **Tether**: a secure, user-space successor to Qnet for QNX 8.0. Chosen after community research
  showed Qnet's removal as an unaddressed gap; no public replacement found (searched 19 Nov 2026).
- 2026-11-19: Path-level proxy of resource-manager operations only; no arbitrary kernel-message forwarding.
  Reason: feasible in user space and avoids Qnet's kernel coupling.
- 2026-11-19: Explicit failure semantics with deadlines on every request, instead of Qnet's hidden blocking.
- 2026-11-19: TLS 1.3 with mutual authentication and pinned certificates; exporter decides permissions and
  maps each peer to an unprivileged local user. Reason: closes the class of bug behind CVE-2017-3891.
- 2026-11-19: No broadcast discovery; static peers.
- 2026-11-19: C17 for tetherd (native QNX APIs). Optional host tools in Python.
- 2026-11-19: Apache-2.0 licence.
- 2026-11-19: Planned category Robotics & Medical (multi-board robots); Automotive avoided because it overlaps the
  author's day job. Final choice at submission.
- 2026-11-20: Development host is Ubuntu in WSL2 with QNX SDP 8.0 and QEMU 10.1.2 (KVM). See docs/VERSIONS.md.
- Fallback if M0 is NO-GO: Knot, a message-passing hang and deadlock detector.
