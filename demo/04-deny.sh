#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Scene: B decides every permission (devctl allowlist, export list, pinned certificate); denials are logged.
# shellcheck source=demo/lib.sh
source "$(dirname "$0")/lib.sh"
show a "demo-client /net/qnxqemu-b/dev/demo_sensor calibrate 5"
show a "cat /net/qnxqemu-b/etc/passwd"
show a "./rogue-peer"
show b "./denials 3"
