# Blockers

Per entry: date, task, what failed, what was tried (at least two approaches), what the human must do.


## 2026-11-21: M5.2, 64 blocking FIFO opens: intermittent EBUSY from B's open() — RESOLVED 2026-11-21

**Resolved.** Cause measured on B without Tether (`tests/tools/fifo_busy.c`, M5.2 §5): QNX's pipe manager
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
