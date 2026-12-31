#!/bin/bash
# Ensure UniXNU's Linux TargetConditionals.h is visible to the kernel compiles.
TREE=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
SRC=/root/UniXNU/scripts/linux/TargetConditionals.h
[ -f "$SRC" ] || { echo "missing $SRC"; exit 1; }
for d in \
  "$TREE/.cache/fakeroot/usr/local/include" \
  "$TREE/.cache/fakeroot/usr/local/include/kernel" \
  "$TREE/.cache/fakeroot/usr/include" \
  /root/unixnu-toolchain/CommandLineTools/SDKs/MacOSX.sdk/usr/include ; do
  mkdir -p "$d"
  cp -f "$SRC" "$d/TargetConditionals.h"
done
echo "TargetConditionals.h placed in $(echo 4) locations"
