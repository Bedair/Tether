#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Record a command and its output into an evidence folder.
# Usage: scripts/evrun.sh <evidence-dir> <command...>
# Appends the command to <dir>/commands.txt and the command plus output to <dir>/output.txt.
set -u
dir=$1; shift
mkdir -p "$dir"
cmd="$*"
printf '%s\n' "$cmd" >> "$dir/commands.txt"
{
  printf '\n$ %s\n' "$cmd"
  bash -c "$cmd" 2>&1
  rc=$?
  printf '[exit %d]\n' "$rc"
} | tee -a "$dir/output.txt"
