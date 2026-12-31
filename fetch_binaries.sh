#!/bin/bash
set -eu
MU=/root/uefi-work/Mu-Silicium
D="$MU/Binaries"
if [ -f "$D/.fetched" ]; then
  echo "Binaries already fetched"
else
  mkdir -p "$D"
  for ref in main master; do
    if curl -fL --retry 2 --connect-timeout 25 -o /tmp/bins.tgz "https://codeload.github.com/Project-Silicium/Device-Binaries/tar.gz/$ref"; then
      tar xzf /tmp/bins.tgz -C "$D" --strip-components=1
      touch "$D/.fetched"
      echo "fetched Device-Binaries ($ref)"
      break
    fi
  done
fi
ls "$D" | head -6
find "$D" -maxdepth 2 -iname "redwood*" 2>/dev/null | head -3
