#!/bin/bash
set -eu
U=/root/uefi-work/Mu-Silicium
W=/tmp/shimtest
rm -rf "$W"; mkdir -p "$W"
/usr/lib/llvm-18/bin/clang --target=aarch64-none-elf -c \
    -DFD_BASE=0x9FD00000 -DFD_SIZE=0x200000 -DREQUIRES_KERNEL_HEADER=1 \
    "$U/BootShim/BootShim.S" -o "$W/shim.o"
/usr/local/bin/llvm-objcopy -O binary "$W/shim.o" "$W/shim.bin"
ls -l "$W/shim.bin"
echo "--- first 64 bytes ---"
xxd -l 64 "$W/shim.bin"
echo "--- symbols ---"
/usr/local/bin/llvm-nm -n "$W/shim.o" | grep -i payload || true
echo "--- BootShim.S header area ---"
grep -n "REQUIRES_KERNEL_HEADER\|ARM\|quad" "$U/BootShim/BootShim.S" | head -12
