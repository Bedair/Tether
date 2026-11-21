#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M3.3 blocking open (M0 lesson 5): an exported FIFO with no writer must not hold exporter workers.
# 20 such opens get ETIMEDOUT at the deadline while a normal read on the same peer answers within 50 ms;
# the slots are free again afterwards; after a writer appears nothing leaks. QEMU, not representative.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_start
ta "cat $NET/data/share/hello.txt" >/dev/null

echo "== 1. 20 opens of a FIFO without a writer, and a normal read meanwhile"
ta "python3 tether/tests/tt.py par-open 20 $NET/data/share/fifo > /tmp/fifo20.out 2>&1 &
    sleep 0.5; python3 tether/tests/tt.py time-open $NET/data/share/hello.txt; python3 tether/tests/tt.py time-open $NET/dev/zero
    sleep 2.5; cat /tmp/fifo20.out" | tee "$SCRATCH/a"
ms=$(sed -n 's/^ok in \([0-9]*\)\..*/\1/p' "$SCRATCH/a" | sort -n | tail -1)
[ -n "$ms" ] && [ "$ms" -lt 50 ]; check $? "normal opens+reads on the same peer answer within 50 ms while 20 opens are held (max ${ms} ms)"
grep -qE '^ETIMEDOUT count=20 min_ms=(199[0-9]|20[0-9][0-9])\.[0-9] max_ms=(199[0-9]|20[0-9][0-9]|21[0-4][0-9])\.' "$SCRATCH/a"
check $? "all 20 held opens get ETIMEDOUT at the 2 s deadline"

echo "== 2. the exporter released the 20 slots (the blocked open() calls were interrupted)"
ta "python3 tether/tests/tt.py par-open 32 $NET/data/share/fifo" | tee "$SCRATCH/b"
grep -q '^ETIMEDOUT count=32 ' "$SCRATCH/b" && ! grep -q EAGAIN "$SCRATCH/b"
check $? "32 new held opens (= max_inflight_per_peer) are all admitted: no slot is still held"
tb 'grep -c "late open" /tmp/tetherd.log; true'

echo "== 3. a writer appears: the FIFO works, and nothing leaks"
tb "sudo -n sh -c 'echo fifo-data > /data/share/fifo' &
    sleep 0.3"
r=$(ta "cat $NET/data/share/fifo"); echo "read: $r"
[ "$r" = fifo-data ]; check $? "with a writer present the remote FIFO open and read work"
sleep 0.5
w=$(tb 'sudo -n pidin -p tetherd -F "%a %U" | awk "\$2==901{print \$1}" | head -1')
tb "sudo -n pidin -p $w fds" | tee "$SCRATCH/f"
! grep -q 'share/fifo' "$SCRATCH/f"; check $? "the worker on B holds no FIFO descriptor afterwards"
[ "$(status_field in_flight)" = 0 ] && [ "$(status_field open_handles)" = 0 ]; check $? "nothing in flight and no OCB left on A"
[ "$(status_field link_losses)" = 0 ]; check $? "the link stayed up"
tether_stop
finish
