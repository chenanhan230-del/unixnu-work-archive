#!/bin/bash
# Rebuild UniXNU.efi against the pinned Mu_Basecore feed.
set -eu
export UNIXNU_EDK2=/root/UniXNU/out/feeds/mu_basecore-8f10084c
export UNIXNU_BUILD_DIR=/root/unixnu-pkg-build
export PATH=/usr/lib/llvm-18/bin:/root/bin:/usr/local/bin:/usr/bin:/bin
mkdir -p "$UNIXNU_BUILD_DIR"
cd /root/UniXNU/package
exec ./build.sh -b DEBUG -t CLANGPDB
