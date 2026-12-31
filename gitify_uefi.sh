#!/bin/bash
set -eu
U=/root/uefi-work/Mu-Silicium
cd "$U"
if [ ! -d .git ]; then
  git init -q .
  git config user.email unixnu@local
  git config user.name unixnu
  git add -A >/dev/null 2>&1 || true
  git commit -qm "local Mu-Silicium snapshot (redwood platform added)" >/dev/null 2>&1 || true
fi
git rev-parse --short HEAD
