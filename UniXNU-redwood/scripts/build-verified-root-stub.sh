#!/bin/bash
# Bring-up replacement for build-root-policy-archive.py: builds the empty verified-root policy archive.
set -eu
tree=${1:-.}
kit="$tree/kits/VerifiedRoot"
out="$tree/build/verified-root"
mkdir -p "$out"
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    -I "$kit/include" "$kit/stub/verified_root_stub.c" -o "$out/verified_root_stub.o"
rm -f "$out/libVerifiedRoot.a"
xcrun ar rcs "$out/libVerifiedRoot.a" "$out/verified_root_stub.o"
echo "$out/libVerifiedRoot.a"
