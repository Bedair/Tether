#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Scene: unchanged programs on A use B's devices and files through /net/qnxqemu-b.
# shellcheck source=demo/lib.sh
source "$(dirname "$0")/lib.sh"
show a "ls /net/qnxqemu-b/dev"
show a "demo-client /net/qnxqemu-b/dev/demo_sensor read"
show a "cat /net/qnxqemu-b/data/share/hello.txt"
