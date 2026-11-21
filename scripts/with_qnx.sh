#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Run a command with the QNX SDP 8.0 environment loaded (QNX_HOST, QNX_TARGET, qcc on PATH).
# Usage: scripts/with_qnx.sh <command...>
set -u
if [ -z "${QNX_HOST:-}" ]; then
    env_file=${QNX_SDP_ENV:-$HOME/qnx800/qnxsdp-env.sh}
    if [ ! -f "$env_file" ]; then
        echo "with_qnx: QNX SDP 8.0 environment not found at $env_file."
        echo "  fix: install SDP 8.0 into ~/qnx800, or set QNX_SDP_ENV=/path/to/qnxsdp-env.sh"
        exit 1
    fi
    # shellcheck source=/dev/null
    source "$env_file" >/dev/null
fi
if ! command -v qcc >/dev/null 2>&1; then
    echo "with_qnx: qcc not on PATH after loading the SDP environment."
    echo "  fix: check \$QNX_HOST/usr/bin (QNX_HOST=$QNX_HOST)"
    exit 1
fi
exec "$@"
