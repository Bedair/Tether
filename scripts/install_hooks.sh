#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Install the pre-push gate (scripts/prepush_check.sh) as .git/hooks/pre-push. Idempotent.
set -eu
cd "$(git rev-parse --show-toplevel)"
mkdir -p logs
cat >.git/hooks/pre-push <<'EOF'
#!/bin/bash
# Installed by scripts/install_hooks.sh. Never bypass with --no-verify.
exec "$(git rev-parse --show-toplevel)/scripts/prepush_check.sh"
EOF
chmod +x .git/hooks/pre-push
echo "pre-push hook installed -> scripts/prepush_check.sh"
