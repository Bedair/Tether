#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Make sure both QEMU nodes are running and reachable over SSH, then sync their clocks to the host
# (the VMs run no NTP; skew broke certificate validity in M0.6) and set B's hostname.
#   scripts/nodes_up.sh          exit 0 when A and B both answer over SSH
# Starts a missing VM in tmux (A: session qnxqemu via mkqnximage --run; B: scripts/qemu_b.sh start).
# If a session exists but the node does not answer within WAIT_S, the session is killed and restarted once.
set -u
cd "$(dirname "$0")/.." || exit 1
WAIT_S=${WAIT_S:-240}
QEMU_A_DIR=${QEMU_A_DIR:-$HOME/qnx800/images/qemu/qemu}
SSH_OPTS="-i $HOME/.ssh/qnx_qemu_ed25519 -o UserKnownHostsFile=$HOME/.ssh/known_hosts_qnxqemu -o ConnectTimeout=5 -o BatchMode=yes"
log() { echo "[$(date '+%F %T')] nodes_up: $*"; }

# shellcheck source=/dev/null
ip_a() { (source ~/qnx800/qnxsdp-env.sh >/dev/null 2>&1 && cd "$QEMU_A_DIR" && mkqnximage --getip 2>/dev/null); }
ip_b() { scripts/qemu_b.sh ip 2>/dev/null; }
start_a() { tmux new -s qnxqemu -d "cd ~/qnx800 && source qnxsdp-env.sh && cd '$QEMU_A_DIR' && mkqnximage --run"; }
start_b() { scripts/qemu_b.sh start >/dev/null; }

# reachable NAME IPFUNC -> prints the IP when ssh works
reachable() {
    local ip
    ip=$($2) || return 1
    [ -n "$ip" ] || return 1
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$ip" true 2>/dev/null || return 1
    echo "$ip"
}

wait_up() {   # NAME SESSION IPFUNC STARTFUNC
    local name=$1 session=$2 ipf=$3 startf=$4 ip t attempt
    for attempt in 1 2; do
        if ! tmux has-session -t "$session" 2>/dev/null; then
            log "$name: no tmux session $session, starting it"
            $startf
        fi
        for ((t = 0; t < WAIT_S; t += 5)); do
            if ip=$(reachable "$name" "$ipf"); then
                log "$name: up at $ip"
                echo "$ip" >"logs/ip_$name"
                return 0
            fi
            sleep 5
        done
        if [ "$attempt" = 1 ]; then
            log "$name: not reachable after ${WAIT_S}s, killing session $session and restarting once"
            [ "$name" = b ] && scripts/qemu_b.sh stop >/dev/null 2>&1
            tmux kill-session -t "$session" 2>/dev/null
            sleep 3
        fi
    done
    log "$name: FAILED to come up (console: tmux attach -t $session)"
    return 1
}

mkdir -p logs
rc=0
wait_up a qnxqemu ip_a start_a || rc=1
wait_up b qnxqemu-b ip_b start_b || rc=1
[ "$rc" = 0 ] || exit 1

# QNX measures the cycle-counter frequency at boot; on this host the measurement is sometimes off by 5 %,
# and then that node's clock runs slow and every timing is wrong (AUDIT.1, scripts/check_clock_rate.py).
# Reboot the node furthest from the host's speed, at most RATE_TRIES times.
RATE_TRIES=${RATE_TRIES:-4}
for ((try = 1; ; try++)); do
    out=$(python3 -I scripts/check_clock_rate.py "$(cat logs/ip_a)" "$(cat logs/ip_b)"); r=$?
    echo "$out" | while IFS= read -r l; do log "$l"; done
    [ "$r" = 0 ] && break
    if [ "$r" != 1 ] || [ "$try" -gt "$RATE_TRIES" ]; then log "node clocks still wrong (after $((try - 1)) reboots)"; rc=1; break; fi
    odd=$(echo "$out" | sed -n 's/.*; reboot \([0-9.]*\) .*/\1/p')
    [ -z "$odd" ] && odd=$(echo "$out" | sed -n 's/^clock-rate: FAIL \([0-9.]*\):.*/\1/p' | head -1)
    if [ "$odd" = "$(cat logs/ip_b)" ]; then
        log "b: rebooting for a correct clock calibration (try $try of $RATE_TRIES)"
        scripts/qemu_b.sh stop >/dev/null 2>&1; tmux kill-session -t qnxqemu-b 2>/dev/null; sleep 3
        wait_up b qnxqemu-b ip_b start_b || { rc=1; break; }
    else
        log "a: rebooting for a correct clock calibration (try $try of $RATE_TRIES)"
        tmux kill-session -t qnxqemu 2>/dev/null; sleep 3
        wait_up a qnxqemu ip_a start_a || { rc=1; break; }
    fi
done
[ "$rc" = 0 ] || exit 1

for n in a b; do
    ip=$(cat "logs/ip_$n")
    # shellcheck disable=SC2086
    ssh $SSH_OPTS "qnxuser@$ip" "sudo -n toybox date -u -s @$(date +%s) >/dev/null" || { log "$n: clock sync failed"; rc=1; }
done
# shellcheck disable=SC2086
ssh $SSH_OPTS "qnxuser@$(cat logs/ip_b)" 'sudo -n hostname qnxqemu-b' || rc=1
for n in a b; do
    # shellcheck disable=SC2086
    log "$n: $(ssh $SSH_OPTS "qnxuser@$(cat "logs/ip_$n")" 'uname -n; toybox date -u +%T' | tr '\n' ' ')(host $(date -u +%T))"
done
exit "$rc"
