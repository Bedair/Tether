# Environment facts

Written from real checks on 2026-11-20. Evidence: `evidence/00-smoke/` (setup), `evidence/M0.1/` (abilities),
`evidence/M0.4/` (second node). Keep this file current; never delete it.

## Host

- Windows with WSL2, Ubuntu; kernel `6.18.58.1-microsoft-standard-WSL2`, x86_64.
- QNX SDP 8.0 in `~/qnx800`. Always `source ~/qnx800/qnxsdp-env.sh` first
  (`QNX_HOST=~/qnx800/host/linux/x86_64`, `QNX_TARGET=~/qnx800/target/qnx`).
- Compiler: `qcc` with GCC 12.2.0 (`ntox86_64-gcc (QNX8.0.0-...) 12.2.0`). Targets available:
  `gcc_ntox86_64` (default), `gcc_ntox86_64_cxx`, `gcc_ntox86_64_gpp`, `gcc_ntoaarch64le`, `_cxx`, `_gpp`.
  Always pass `-Vgcc_ntox86_64` explicitly.
- QEMU 10.1.2 in `/usr/local/bin`, KVM available (`/dev/kvm`, user is in group `kvm`).
- Networking: libvirt bridge `virbr0` (192.168.122.1/24, DHCP). QEMU joins it with `-netdev bridge,br=virbr0`
  through the setuid helper `/usr/local/libexec/qemu-bridge-helper`; `/etc/qemu/bridge.conf` has `allow virbr0`.
  No host sudo is needed to start a VM.
- SDK OpenSSL headers: 3.0.22 (`$QNX_TARGET/usr/include/openssl/opensslv.h`); libraries `libssl.so.3`,
  `libcrypto.so.3` in `$QNX_TARGET/x86_64/usr/lib`.

## Target A (QEMU quick-start image)

- Runtime folder: `~/qnx800/images/qemu/qemu` (unpacked from `qnx_sdp8.0_qemu_quickstart_20260902.tar.gz.*`
  with `unpack_qemu_image.sh` in `~/qnx800/images/qemu`). Prebuilt disk `output/disk-qemu` (48 GB).
- Options (from `output/options`): arch x86_64, 4 CPUs, 4 GB RAM, `--ip=dhcp`, hostname `qnxqemu`,
  MAC `52:54:00:cf:bf:ed`, graphics no, `--root=no`, users `root:qnxuser:user1..user6`.
- Boot: `tmux new -s qnxqemu -d 'cd ~/qnx800 && source qnxsdp-env.sh && cd images/qemu/qemu && mkqnximage --run'`.
  Console: `tmux attach -t qnxqemu` (exit QEMU with `Ctrl-a x`). Screen/graphics errors on the console are
  expected (no graphics).
- IP: `cd ~/qnx800/images/qemu/qemu && mkqnximage --getip` (was 192.168.122.146 on 2026-11-20; it can change).
- SSH: `ssh -i ~/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=~/.ssh/known_hosts_qnxqemu qnxuser@<ip>`.
  Root login is disabled. Helper: `source scripts/qnxenv.sh` gives `ta <cmd>` and `$TA_IP`.
- `uname -a`: `QNX qnxqemu 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`.
- Target OpenSSL: `OpenSSL 3.0.20 7 Apr 2026 (Library: OpenSSL 3.6.3 9 Jun 2026)` (`/system/bin/openssl`).
- Useful tools on the image: `pidin`, `slay`, `on`, `ability`, `sudo`, `python3`, `gcc`, `tcpdump`, `iperf3`.
  There is no `date` command (use `toybox date`).

## Root and abilities (M0.1)

- `qnxuser` is in group `sudo`, and `/etc/sudoers` grants `NOPASSWD: ALL` (`sudo -n -l`). The human approved
  using sudo on the targets (not on the WSL host) on 2026-11-20.
- An unprivileged process cannot attach a path: `resmgr_attach()` fails with `EPERM`, and
  `on -A nonroot,allow,pathspace` is refused for a non-root caller.
- Working methods:
  1. start as root and drop privileges in the program after `resmgr_attach()` (the spike proxy does this:
     `sudo ./proxy -L -u 1000`), or
  2. `sudo on -u qnxuser -A nonroot,allow,pathspace <prog>`: runs as uid 1000 with only PATHSPACE added.
- Ability needed to attach `/net/<node>`: `PROCMGR_AID_PATHSPACE`. No image rebuild is required.

## Target B (second QEMU node, M0.4)

- Runtime folder `~/qnx800/images/qemu-b/qemu`: a second unpack of the same quick-start tarball
  (`cat ../qemu/qnx_sdp8.0_qemu_quickstart_20260902.tar.gz.* | tar -xzf -` in `~/qnx800/images/qemu-b`), with
  its own 48 GB disk. No image rebuild (approved by the human on 2026-11-20).
- Start/stop/IP: `scripts/qemu_b.sh start|stop|ip`. It runs QEMU directly (2 CPUs, 2 GB, KVM) in tmux session
  `qnxqemu-b` on `virbr0` with MAC `52:54:00:cf:bf:ee`. The tarball's default MAC equals A's, so
  `mkqnximage --getip` in B's folder would report A's address; `scripts/qemu_b.sh ip` reads the libvirt lease
  file `/var/lib/libvirt/dnsmasq/virbr0.status` by B's MAC instead. IP on 2026-11-20: 192.168.122.147.
- SSH: same key and known_hosts file as A (the image copy has the same pregenerated host key). The public key
  was installed once for `qnxuser` from B's serial console (documented quick-start default login).
  Helper: `source scripts/qnxenv.sh` gives `tb <cmd>` and `$TB_IP`.
- Hostname is `qnxqemu` from the image; after each boot run `tb 'sudo -n hostname qnxqemu-b'` (runtime only)
  so the nodes can be told apart. `uname -a`: `QNX qnxqemu-b 8.0.0 2026/06/05-16:26:03EDT x86pc x86_64`.
- A and B reach each other over ICMP and TCP (evidence `evidence/M0.4/`).

## Windows power settings (changed 2026-11-20 for unattended runs; restore on 15 Dec)

Queried with `powercfg.exe /query SCHEME_CURRENT SUB_SLEEP <setting>` from WSL before changing.

| Setting | Original (AC) | Now (AC) | Restore command (run from WSL) |
|---|---|---|---|
| Sleep after (`STANDBYIDLE`) | `0x00000000` = never (already off) | 0 = never | `powercfg.exe /change standby-timeout-ac 0` (no change needed) |
| Hibernate after (`HIBERNATEIDLE`) | `0x00002a30` = 10800 s = 180 min | 0 = never | `powercfg.exe /change hibernate-timeout-ac 180` |

DC (battery) values were not changed (sleep on battery: `0x708` = 30 min). The display still turns off after
5 min on AC; that does not stop the VMs.

## Node clocks

The QEMU nodes run no NTP. `scripts/nodes_up.sh` sets both clocks from the host before every unattended
iteration with `sudo -n toybox date -u -s @<host epoch>` (on 2026-11-20 B was about 2 min ahead of the host).
