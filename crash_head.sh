#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
cd "$T" || exit 1
/root/unixnu-toolchain/llvm/bin/clang-24 -xc++ \
  drivers/NativeUfs/NativeUfs.cpp -o /tmp/ufs.o \
  --target=arm64-apple-ios17.0 --driver-mode=g++ -c -std=gnu++2b -fsized-deallocation \
  -fapple-kext -g -nostdlibinc -ferror-limit=1 \
  -I drivers/NativeUfs -I kits/VerifiedRoot/include 2>/tmp/ufs-crash.txt
echo "rc=$?"
echo "== first 25 lines of the crash report =="
head -25 /tmp/ufs-crash.txt
