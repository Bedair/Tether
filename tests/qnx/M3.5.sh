#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M3.5 examples/demo-sensor: the resource manager on B and the demo client, locally on B and from A
# through Tether (allowed devctls work, DCMD_DEMO_CALIBRATE is refused by B's policy for A only).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_start
DC=/data/tether/bin/demo-client
echo "== on B, locally"
tb "ls -l /dev/demo_sensor; $DC /dev/demo_sensor read; $DC /dev/demo_sensor reset; $DC /dev/demo_sensor rate 20; $DC /dev/demo_sensor calibrate 0; $DC /dev/demo_sensor stats" | tee "$SCRATCH/b"
grep -q '^crw-rw-rw-' "$SCRATCH/b" && grep -q 'demo_sensor seq=' "$SCRATCH/b"; check $? "demo-sensor serves /dev/demo_sensor on B"
grep -q 'rate set to 20 Hz' "$SCRATCH/b" && grep -q 'calibration offset set to 0' "$SCRATCH/b" && grep -qE 'reads=0 devctls=[0-9]+ rate_hz=20' "$SCRATCH/b"
check $? "local devctls: reset, rate, calibrate, stats"
[ "$(tb "cat /dev/demo_sensor | wc -l" | tr -d ' ')" = 1 ]; check $? "cat prints one reading, then EOF"
echo "== on A, through /net/qnxqemu-b"
ta "$DC $NET/dev/demo_sensor watch 5 100" | tee "$SCRATCH/a"
[ "$(grep -c 'demo_sensor seq=.* temp_c=[0-9]*\.[0-9]* rate_hz=20 ' "$SCRATCH/a")" = 5 ]; check $? "5 remote readings (watch)"
ta "$DC $NET/dev/demo_sensor rate 100; $DC $NET/dev/demo_sensor stats" | tee "$SCRATCH/s"
grep -q 'rate_hz=100' "$SCRATCH/s"; check $? "remote SET_RATE and GET_STATS"
r=$(ta "$DC $NET/dev/demo_sensor calibrate 999"); echo "$r"
echo "$r" | grep -q 'Permission denied'; check $? "remote CALIBRATE refused by B's policy"
ta "$DC $NET/dev/demo_sensor rtt 200" | tee "$SCRATCH/r"
grep -q 'rtt .* n=200 open+read+close us: p50=' "$SCRATCH/r"; check $? "200 remote open+read+close round trips (QEMU, not representative)"
tb "$DC /dev/demo_sensor rtt 200"
tether_stop
finish
