# Blockers

Per entry: date, task, what failed, what was tried (at least two approaches), what the human must do.


## 2026-11-21: M5.2, 64 blocking FIFO opens: intermittent EBUSY from B's open() — RESOLVED 2026-11-21

**Resolved.** Cause measured on B without Tether (`tests/tools/fifo_busy.c`, now in `tests/qnx/fifo_ebusy.sh`,
`evidence/fifo_ebusy/`, a platform observation, not a Tether check): QNX's pipe manager
answers FIFO opens that arrive while other blocked opens of the same FIFO are being interrupted with EBUSY;
the test's writer sometimes arrived after the 2 s deadline. Test fixed (8 s deadline for that section) and
stale writers released by `scripts/node_setup.sh`; details in docs/DECISIONS.md. Original entry below.


**What fails.** `tests/qnx/M5.2.sh` check "64 concurrent blocking opens (FIFO): all 64 succeed once the
writer appears". In every full `make verify-qnx` run (3 of 3: `logs/review/02`, `logs/regress`,
`logs/regress2`) and in 2 of about 30 single runs, all 32 opens that are blocked on B's FIFO at the same time
fail with EBUSY from the real `open()` in B's exporter worker (audited as `result=Resource busy`), 0.3-1.2 s
in, before the writer appears; the requests sent later succeed or reach the 2 s deadline. The check of the
[REVIEW] item itself (requests beyond the window wait on A: 32 waits, B never refuses) passes in every run.

**What was fixed on the way** (docs/DECISIONS.md): the test's timer race (writer now triggered by state), B
released a request's slot only after the reply (spurious EAGAIN), and B's deadline reaper could cancel a job
before it was set up (spurious ETIMEDOUT at ~480 ms; 10 of 10 repro runs clean after the fix).

**What was tried to find the EBUSY** (all measured on node B): (1) the pipe manager alone, 6 rounds of 64
blocked opens from one process as uid 901: all ok; (2) `TimerTimeout()` before each open, 12 rounds x 32: all
ok; (3) exporter without `TimerTimeout()` before `open()`: no change; (4) B's process list after a full suite
(nothing left over) and 3 repro runs straight after a full suite: all ok; (5) M3.3+M5.2 and M5.1+M5.2: ok.
It only shows when 32 opens through the exporter are blocked in the pipe manager at the same time, and mostly
after the other tests have run.

**What the human could do.** Decide whether to (a) keep the strict check and accept a failing M5.2 in full
runs until the cause is found (next idea: `tracelogger` on B during a failing full run, to see which message
the pipe manager answers with EBUSY), or (b) change the test to use a slow demo device instead of a FIFO for
the 64-client window case. Unattended runs keep (a): a check is not loosened without a cause.

## 2026-11-21: M3.2 §6 window check: intermittent EBUSY from B's FIFO open() in one full run — RESOLVED 2026-11-22

**Resolved** (human decision 2026-11-22, docs/DECISIONS.md). The `EBUSY` is QNX pipe-manager behaviour,
reproduced on B with no Tether process running (`tests/qnx/fifo_ebusy.sh`, `evidence/fifo_ebusy/`: EBUSY in
5 of 5 rounds). The window check no longer uses a FIFO: it holds 40 reads on B's slow device
`/dev/spike_slow` (`tests/qnx/M3.2.sh` §6, `evidence/M3.2/`). That change exposed a real exporter bug (a slow
device's `close()` blocked B's link I/O thread and the link went down), fixed with a closer thread; M3.2
now also checks that the link stays up. Original entry below.


**What fails.** In the full suite `logs/regress4` (summary in `evidence/M7.3/regress-summary.txt`), M3.2's check
"40 blocked opens -> 32 time out at the deadline, 8 get EAGAIN at once" saw 10 opens answered `EBUSY` by
B's pipe manager after 44-131 ms, so B's slots freed early and nobody got `EAGAIN` (19/21). It passed in the
committed evidence, in review run 03, and in 5 of 5 re-runs today with the same binaries (M3.2 alone x3,
M3.1+M3.2 x2). The M7.3 change does not touch the open path.

**Likely cause.** The QNX pipe-manager behaviour measured in M5.2 §5 (`tests/tools/fifo_busy.c`): opens of a
FIFO that arrive while other blocked opens of it are interrupted get `EBUSY`. Here they came before any
Tether deadline, so something else was interrupting openers of B's FIFO at that moment; not yet identified.

**What was tried.** (1) Re-runs of M3.2 alone and after M3.1: all pass. (2) Checked that no test code or
tetherd code on the open path changed since the last full pass.

**What the human could decide.** Whether the window check in M3.2 should use a slow demo device
(`/dev/spike_slow`, 5 s per read) instead of the FIFO, as already proposed for M5.2; unattended runs keep the
strict check until the cause is shown.

## 2026-11-22: M9.1 aarch64 QEMU node: no QEMU aarch64 startup program without a myQNX login — OPEN (task skipped)

**What fails.** `mkqnximage --type=qemu --arch=aarch64le ...` in its own runtime folder
`~/qnx800/images/qemu-arm` stops with `output/build/ifs.build:23 Host file 'startup-qemu-virt' not available`
/ `Failed to create ifs boot image`. The installed SDP 8.0 has no aarch64 startup program at all
(`find ~/qnx800 -iname 'startup-*'` finds none outside x86_64); A's and B's quick-start image is x86_64 only.

**What was tried.** (1) Build from the SDP alone (above). (2) The QNX Software Center CLI lists the package
`com.qnx.qnx800.target.driver.virtio.startup` as accessible; an unmanaged install of only that package into
the runtime folder (not into the SDP, to stay inside the sandbox) downloads nothing and ends with
`Error: Request requires authorization`. A myQNX login is needed and is not available to unattended runs.
Commands and output: `evidence/M9.1/`.

**What the human must do (optional).** Log in to the QNX Software Center (GUI or `qnxsoftwarecenter_clt
-myqnx.user ...`) and install `com.qnx.qnx800.target.driver.virtio.startup` (and, if mkqnximage then
asks for more, the aarch64 virtio drivers), or install the aarch64 QEMU quick-start image if one is offered.
Then a later session can re-open M9.1: the mkqnximage command in `evidence/M9.1/commands.txt` is ready
(MAC 52:54:00:cf:bf:ef, hostname qnxqemu-arm). The aarch64 build itself already compiles cleanly (M7.1).
