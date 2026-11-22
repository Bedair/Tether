#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Scene: pure user space: kill and restart B's tetherd; A reconnects by itself.
# shellcheck source=demo/lib.sh
source "$(dirname "$0")/lib.sh"
show b "./restart-tetherd"
show a "tether status"
show a "cat /net/qnxqemu-b/data/share/hello.txt"
