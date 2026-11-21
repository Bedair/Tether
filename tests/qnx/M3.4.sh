#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M3.4 unchanged tools across nodes: ls, cat, dd, head, od, cp, wc, grep, find, python3 and the demo client
# use /net/qnxqemu-b/... on A exactly as local paths. None of them knows about Tether.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
scripts/node_setup.sh | tail -1
tether_start
S=$NET/data/share
diff <(tb 'ls /data/share') <(ta "ls $S"); check $? "ls of an exported folder equals ls on B"
a=$(ta "ls -la $S/sub" | grep -v ' \.\.$'); b=$(tb 'ls -la /data/share/sub' | grep -v ' \.\.$')
[ "$a" = "$b" ]; check $? "ls -la of a sub-folder matches B (the parent '..' entry may differ: synthetic)"
[ "$(ta "cat $S/hello.txt")" = "hello from node B" ]; check $? "cat"
[ "$(ta "head -c 4 $S/hello.txt")" = hell ]; check $? "head -c"
[ "$(ta "wc -c < $S/big.bin" | tr -d ' ')" = 4194304 ]; check $? "wc -c of a 4 MiB file"
[ "$(ta "grep -c node $S/hello.txt")" = 1 ]; check $? "grep"
[ "$(ta "od -An -tx1 -N4 $NET/dev/zero" | tr -d ' ')" = 00000000 ]; check $? "od of /dev/zero"
ta "rm -f /tmp/big.copy; cp $S/big.bin /tmp/big.copy"
[ "$(ta 'openssl dgst -sha256 -r /tmp/big.copy' | cut -d' ' -f1)" = "$(tb 'openssl dgst -sha256 -r /data/share/big.bin' | cut -d' ' -f1)" ]
check $? "cp of a 4 MiB file from B to A keeps the content (sha256)"
for bs in 512 4096 65536; do
    n=$(ta "dd if=$S/big.bin bs=$bs 2>/dev/null | wc -c" | tr -d ' ')
    [ "$n" = 4194304 ]; check $? "dd bs=$bs reads the whole file"
done
ta "dd if=/dev/zero of=$S/dd_from_a.bin bs=65536 count=16 2>/dev/null"
[ "$(tb 'ls -l /data/share/dd_from_a.bin' | awk '{print $5}')" = 1048576 ]; check $? "dd writes 1 MiB to B (64 KiB writes)"
ta "find $S -name nested.txt" | tee "$SCRATCH/f"
grep -q "^$S/sub/nested.txt$" "$SCRATCH/f"; check $? "find walks the remote tree"
[ "$(ta "python3 -c 'print(open(\"$S/sub/nested.txt\").read().strip())'")" = nested ]; check $? "python3 open/read"
ta "/data/tether/bin/demo-client $NET/dev/demo_sensor read" | tee "$SCRATCH/d"
grep -q '^demo_sensor seq=' "$SCRATCH/d"; check $? "the demo client (an ordinary program) reads the remote sensor"
tb 'rm -f /data/share/dd_from_a.bin /data/share/from_a.txt'; ta 'rm -f /tmp/big.copy'
tether_stop
finish
