#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# M8.1 codelab: run every command block of docs/CODELAB.md in order (host blocks on this host, target
# blocks on node A over ssh) and compare each output with the doc. The transcript lands in the evidence
# folder; make docs-check then checks the doc against it (scripts/codelab.py check).
set -u
here=$(cd "$(dirname "$0")/../.." && pwd)
# shellcheck source=tests/qnx/lib.sh
source "$here/tests/qnx/lib.sh"
cd "$here" || exit 1
# A clean start: nothing of an earlier run may still hold /fwd or /dev/codelab_hello.
# shellcheck disable=SC2016  # $p expands on the target
ta 'for p in step1_hello step2_forward step3_deadline; do sudo -n slay -f -Q $p > /dev/null 2>&1; done; rm -rf /tmp/codelab; true'
python3 -I scripts/codelab.py run --target "qnxuser@$TA_IP" --ssh-opts "$SSH_OPTS" \
    --transcript "$SCRATCH/codelab-transcript.json" | tee "$SCRATCH/codelab-run.txt"
rc=${PIPESTATUS[0]}
check "$rc" "every codelab command ran with the output shown in docs/CODELAB.md ($(grep -c '^== ' "$SCRATCH/codelab-run.txt") blocks)"
grep -q '"target": "'"$TA_IP"'"' "$SCRATCH/codelab-transcript.json"; check $? "the transcript names the QNX node it ran on"
python3 -I scripts/codelab.py check docs/CODELAB.md "$SCRATCH/codelab-transcript.json"; check $? "docs check against this run: excerpts and outputs match"
n=$(ta "pidin -F '%N' | grep -cE 'step1_hello|step2_forward|step3_deadline'")
[ "$n" = 0 ]; check $? "no codelab server left running on the node (found $n)"
finish
