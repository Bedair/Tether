#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# make doctor: environment check with fix hints.
# Exit 2 = stop the run (disk below 10 GB), 1 = problems found, 0 = all checks passed.
# Each check prints "OK", "WARN" (optional tool missing) or "FAIL" with a fix line.
set -u
cd "$(dirname "$0")/.." || exit 1
rc=0
ok()   { echo "doctor: OK   $*"; }
warn() { echo "doctor: WARN $1"; echo "        fix: $2"; }
fail() { echo "doctor: FAIL $1"; echo "        fix: $2"; rc=1; }
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"

# 1. Disk first: below 10 GB the whole run stops.
scripts/check_disk.sh; d=$?
[ "$d" -ge 2 ] && exit 2
[ "$d" -eq 1 ] && rc=1

# 2. QNX SDP 8.0 environment and compiler.
env_file=${QNX_SDP_ENV:-$HOME/qnx800/qnxsdp-env.sh}
if [ -f "$env_file" ]; then
    # shellcheck source=/dev/null
    source "$env_file" >/dev/null
    ok "SDP environment $env_file (QNX_TARGET=$QNX_TARGET)"
    if v=$(qcc -V 2>&1 | grep -m1 -E ',gcc_ntox86_64([[:space:]]|$)'); [ -n "$v" ] && qv=$(qcc -Vgcc_ntox86_64 --version 2>/dev/null | head -1); then
        case "$qv" in
            *12.2.0*) ok "qcc: $qv" ;;
            *) fail "qcc reports '$qv', expected GCC 12.2.0 (SDP 8.0)" "reinstall SDP 8.0 or source the right qnxsdp-env.sh" ;;
        esac
    else
        fail "qcc does not list the gcc_ntox86_64 target" "check the SDP install: qcc -V should list gcc_ntox86_64"
    fi
    if [ -f "$QNX_TARGET/usr/include/openssl/ssl.h" ]; then
        ok "SDK OpenSSL headers ($(sed -n 's/.*OPENSSL_FULL_VERSION_STR "\(.*\)".*/\1/p' "$QNX_TARGET/usr/include/openssl/opensslv.h"))"
    else
        fail "SDK OpenSSL headers missing" "install the OpenSSL package for SDP 8.0 in the QNX Software Center"
    fi
else
    fail "QNX SDP 8.0 environment not found at $env_file" "install SDP 8.0 into ~/qnx800 or set QNX_SDP_ENV"
fi

# 3. Host tools.
if command -v qemu-system-x86_64 >/dev/null; then ok "$(qemu-system-x86_64 --version | head -1)"; else
    fail "qemu-system-x86_64 not found" "install QEMU (docs/VERSIONS.md: QEMU 10.1.2 in /usr/local/bin)"; fi
if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then ok "KVM available"; else
    fail "/dev/kvm not usable" "enable nested virtualisation in WSL2 and add the user to group kvm"; fi
for t in tmux python3 ssh scp; do
    if command -v "$t" >/dev/null; then ok "$t"; else fail "$t not found" "install $t (record in BLOCKERS.md if it needs host sudo)"; fi
done
if command -v shellcheck >/dev/null; then ok "shellcheck $(shellcheck --version | sed -n 's/^version: //p')"; else
    fail "shellcheck not found (needed by make verify-host)" "pip install --user --break-system-packages shellcheck-py"; fi
CLANG=${CLANG:-$HOME/.local/llvm20/bin/clang}
if [ -x "$CLANG" ]; then ok "clang for libFuzzer: $("$CLANG" --version | head -1)"; else
    warn "clang not found at $CLANG: make verify-host replays the fuzz corpus without coverage-guided fuzzing" \
         "download the LLVM 20.1.8 release tarball (LLVM-20.1.8-Linux-X64.tar.xz) into ~/.local/llvm20 (see docs/VERSIONS.md)"; fi

# 4. Targets: reachable over SSH, QNX 8.0, clocks within 2 s of the host.
if [ ! -f "$HOME/.ssh/qnx_qemu_ed25519" ]; then
    fail "SSH key ~/.ssh/qnx_qemu_ed25519 missing" "see docs/VERSIONS.md (SSH)"
fi
for n in a b; do
    if [ ! -s "logs/ip_$n" ]; then
        fail "node $n: no IP in logs/ip_$n" "run scripts/nodes_up.sh"
        continue
    fi
    ip=$(cat "logs/ip_$n")
    # shellcheck disable=SC2086
    if ! out=$(timeout 15 ssh $SSH_OPTS "qnxuser@$ip" 'uname -sr; toybox date -u +%s' 2>/dev/null); then
        fail "node $n ($ip) does not answer over SSH" "run scripts/nodes_up.sh (console: tmux attach -t qnxqemu$([ $n = b ] && echo -b))"
        continue
    fi
    uname_sr=$(echo "$out" | head -1)
    t_node=$(echo "$out" | tail -1)
    t_host=$(date -u +%s)
    if [ "$uname_sr" = "QNX 8.0.0" ]; then ok "node $n ($ip): $uname_sr"; else
        fail "node $n ($ip) runs '$uname_sr', expected QNX 8.0.0" "boot the SDP 8.0 quick-start image"; fi
    skew=$((t_node - t_host)); skew=${skew#-}
    if [ "$skew" -le 2 ]; then ok "node $n clock within ${skew} s of the host"; else
        fail "node $n clock is ${skew} s off the host (certificate checks need < 2 s)" "run scripts/nodes_up.sh (it syncs both clocks)"; fi
done
# Clock speed: the two nodes' boot-time cycle-counter calibrations sometimes differ by 5 % here (AUDIT.1).
if [ -s logs/ip_a ] && [ -s logs/ip_b ]; then
    if out=$(python3 -I scripts/check_clock_rate.py "$(cat logs/ip_a)" "$(cat logs/ip_b)"); then
        ok "$(echo "$out" | sed -n 's/^clock-rate: OK //p')"
        echo "$out" | grep 'of real time' | sed 's/^clock-rate: /        /'
    else
        fail "$(echo "$out" | sed -n 's/^clock-rate: FAIL //p')" \
             "run scripts/nodes_up.sh (it reboots a node whose clock is off)"
    fi
fi

[ "$rc" = 0 ] && echo "doctor: all checks passed" || echo "doctor: problems found (see FAIL lines)"
exit "$rc"
