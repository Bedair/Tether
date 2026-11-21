#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Free-space check for the WSL disk that holds the repo and the QEMU images.
#   scripts/check_disk.sh     exit 0 if >= WARN_GB free, 1 if below WARN_GB (warning), 2 if below MIN_GB (stop)
# overnight.sh and make doctor stop the run on exit code 2.
set -u
MIN_GB=${MIN_GB:-10}
WARN_GB=${WARN_GB:-15}
for d in "$HOME/workspace/Tether" "$HOME/qnx800/images"; do
    [ -d "$d" ] || continue
    free_gb=$(df -BG --output=avail "$d" | tail -1 | tr -dc '0-9')
    if [ "$free_gb" -lt "$MIN_GB" ]; then
        echo "disk: FAIL only ${free_gb} GB free on $(df --output=target "$d" | tail -1) (minimum ${MIN_GB} GB)."
        echo "  fix: delete build/ output and logs/, old QEMU images (~/qnx800/images), or release/ drafts."
        exit 2
    elif [ "$free_gb" -lt "$WARN_GB" ]; then
        echo "disk: WARN ${free_gb} GB free on $d (below ${WARN_GB} GB). Clean up build output and old logs."
        exit 1
    fi
done
echo "disk: OK ${free_gb} GB free"
exit 0
