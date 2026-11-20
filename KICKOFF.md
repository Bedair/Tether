# Kickoff

Your setup (SDP 8.0, licence, QEMU 10.1.2 with KVM, target booted, SSH, hello-world) is done. These steps start Tether.

## 1. Add the pack to your project folder (5 minutes, in WSL)

Use the folder where Claude Code did the setup (it has `docs/VERSIONS.md` and `evidence/00-smoke/`).

```bash
cd ~/path/to/your/project                     # the setup folder
unzip -n ~/Downloads/tether-handoff.zip -d /tmp/tether-pack   # adjust the path to where the zip is
cp -rn /tmp/tether-pack/tether-handoff/. .   # -n: never overwrite your existing files
git init 2>/dev/null; git add -A && git commit -m "Add Tether handoff pack"
chmod +x overnight.sh
```

If `PROGRESS.md` or `docs/DECISIONS.md` already existed, `cp -n` kept yours; merge the new lines by hand
or ask Claude Code to merge them. Never delete `docs/VERSIONS.md` or `evidence/`.
Windows files are reachable from WSL under `/mnt/c/...` (for example `/mnt/c/Users/<you>/Downloads`).

## 2. Run M0 with you present (recommended, 1-3 hours)

M0 is the go/no-go test and will probably need you: running a resource manager needs root-level abilities,
the image disables root login, and a second QEMU node may need `sudo` for networking. Start `claude` in the
folder and paste:

```
Read CLAUDE.md, docs/PLAN.md and spike/SPIKE.md. Do milestone M0 only, in order.
Ask me before any sudo step or image rebuild. Save evidence for each item and finish by writing
docs/M0_RESULT.md with GO or NO-GO. Do not start M1.
```

- **GO:** continue with step 3.
- **NO-GO:** paste `docs/M0_RESULT.md` here and we decide between a fix and the fallback (Knot).

## 3. Overnight runs (after GO)

Before you leave it:
- Windows must not sleep: Settings > System > Power > set sleep to Never while plugged in.
- Target A runs in tmux (`qnxqemu`); target B too if M0.4 created it.
- Start with a small run and check usage the next morning.

```bash
tmux new -s tether
MAX_ITER=3 MAX_TURNS=150 ITER_TIMEOUT=3h ./overnight.sh
# stop early: touch STOP     progress: tail -f logs/overnight.log
```

The script uses `--permission-mode acceptEdits` with a tool allowlist that includes general shell access.
Your WSL user holds the QNX licence and the SSH key, so read each morning's report and keep sudo password-protected.
Only use `--dangerously-skip-permissions` in a disposable VM.

## 4. Morning review (15 minutes)

1. `MORNING_REPORT.md`, then `BLOCKERS.md`.
2. Run `make verify-host` and `make verify-qnx` yourself.
3. Check `evidence/`: real `uname -a` from the targets, real timestamps.
4. Read `docs/DECISIONS.md`; veto anything by editing `docs/PLAN.md` or `CLAUDE.md`.
5. Spot-check three README claims against code and evidence; delete what you cannot verify.

## Your own tasks

- 22 Nov: M0 done (GO or NO-GO).
- By 5 Dec: Raspberry Pi 5 with QNX and an I2C sensor, if you want the hardware shot (optional).
- By 12 Dec: record the video from `docs/DEMO_SCRIPT.md`; upload to YouTube as public.
- 13 Dec: employment-contract check, final claim review, make the repository public.
- 14 Dec: submit on Devpost (deadline 15 Dec 20:00 Berlin time).
