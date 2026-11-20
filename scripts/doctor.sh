#!/bin/bash
# make doctor: environment check with fix hints. Exit 2 = stop the run (disk below 10 GB), 1 = problems found.
# M1 extends this (SDK env, qcc, QEMU, targets, clocks); keep the disk check first.
set -u
cd "$(dirname "$0")/.." || exit 1
rc=0
scripts/check_disk.sh; d=$?
[ "$d" -ge 2 ] && exit 2
[ "$d" -eq 1 ] && rc=1
exit "$rc"
