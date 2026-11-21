#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Pre-push gate. Installed as .git/hooks/pre-push by scripts/install_hooks.sh; overnight.sh pushes only
# through it. Fails (exit 1) if anything that would be pushed contains:
#   - private key material (PEM/OpenSSH private keys) or key files (*.pem, *.key, *_ed25519, id_rsa, ...)
#   - QNX SDK or licence files (qnxsdp-env.sh, *.qlic, .qnx/, SDK paths, QNX/BlackBerry copyright headers)
#   - ELF binaries (build output) or any file over 5 MB
# and it runs `make verify-host`, which must pass.
# Usage: as a hook (git passes refs on stdin), or by hand: scripts/prepush_check.sh [--range A..B]
set -u
cd "$(git rev-parse --show-toplevel)" || exit 1
MAX_BYTES=$((5 * 1024 * 1024))
fail=0
bad() { echo "prepush: FAIL $*"; fail=1; }

# Commits to check: from hook stdin, or --range, or everything not on origin/main.
ranges=()
if [ "${1:-}" = "--range" ]; then
    ranges+=("$2")
elif [ ! -t 0 ]; then
    while read -r _lref lsha _rref rsha; do
        [ -z "${lsha:-}" ] && continue
        [[ "$lsha" =~ ^0+$ ]] && continue          # branch deletion
        if [[ "$rsha" =~ ^0+$ ]]; then ranges+=("$lsha"); else ranges+=("$rsha..$lsha"); fi
    done
fi
if [ ${#ranges[@]} -eq 0 ]; then
    if git rev-parse -q --verify origin/main >/dev/null; then ranges+=("origin/main..HEAD"); else ranges+=("HEAD"); fi
fi

for range in "${ranges[@]}"; do
    tip=${range##*..}
    # 1. Every file path added or changed in the range, plus the full tree at the tip.
    paths=$( { git log --format= --name-only "$range"; git ls-tree -r --name-only "$tip"; } | sort -u)
    while IFS= read -r p; do
        [ -z "$p" ] && continue
        case "$p" in
            *.pem|*.key|*.p12|*.pfx|*_ed25519|*_rsa|*_ecdsa|id_*|*.qlic|*.lic) bad "key/licence file: $p" ;;
            .qnx/*|*/.qnx/*|qnx800/*|*/qnxsdp-env.sh|qnxsdp-env.sh) bad "QNX SDK/licence path: $p" ;;
            */target/qnx/*|*/host/linux/x86_64/*|*/usr/include/sys/neutrino.h) bad "QNX SDK file: $p" ;;
        esac
    done <<<"$paths"
    # 2. Content of every blob added in the range (history included, so a key deleted later still fails).
    while read -r obj path; do
        [ -z "${obj:-}" ] && continue
        size=$(git cat-file -s "$obj" 2>/dev/null) || continue
        [ "$size" -gt "$MAX_BYTES" ] && bad "file over 5 MB ($size bytes): $path"
        head4=$(git cat-file -p "$obj" | head -c 4 | od -An -tx1 | tr -d ' \n')
        [ "$head4" = "7f454c46" ] && bad "ELF binary (build output): $path"
        if git cat-file -p "$obj" | grep -aqE -- '-----BEGIN ([A-Z0-9]+ )?PRIVATE[ ]KEY-----|BEGIN OPENSSH PRIVATE[ ]KEY'; then
            bad "private key material in: $path"
        fi
        if git cat-file -p "$obj" | head -c 4096 | grep -aqiE 'Copyright.{0,60}(QNX[ ]Software[ ]Systems|Black[B]erry)'; then
            bad "QNX/BlackBerry copyrighted file (SDK copy?): $path"
        fi
    done < <(git rev-list --objects "$range" | awk 'NF==2' | sort -u -k1,1)
done

# 3. Host verification must pass.
if make -n verify-host >/dev/null 2>&1; then
    if ! make -s verify-host >logs/prepush_verify_host.log 2>&1; then
        bad "make verify-host failed (see logs/prepush_verify_host.log)"
    fi
else
    bad "make verify-host does not exist yet (create it in M1); refusing to push unverified code"
fi

if [ "$fail" = 0 ]; then echo "prepush: OK (${ranges[*]})"; else echo "prepush: push refused"; fi
exit "$fail"
