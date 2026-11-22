#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Scene: a silent link cut: detected by heartbeats, the request during the cut fails explicitly, recovery by itself.
# shellcheck source=demo/lib.sh
source "$(dirname "$0")/lib.sh"
show a "./cut-link"
show a "grep -E '^(state|link_losses|last_outage_ms):' /net/qnxqemu-b/.status"
