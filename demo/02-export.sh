#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Scene: B exports only what its policy lists; A sees the link up and the exports it may use.
# shellcheck source=demo/lib.sh
source "$(dirname "$0")/lib.sh"
show b "./show-export /dev/demo_sensor"
show a "tether status"
show a "tether ls qnxqemu-b"
