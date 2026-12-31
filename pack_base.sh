#!/bin/bash
# Build a raw shim+FD boot image for a given FD_BASE, so several candidate addresses can be tried.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
BASE=$1
MODE=${2:-RELEASE}
FD="$MU/Build/redwoodPkg/${MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd"
SIZE=$(stat -c %s "$FD")

/usr/lib/llvm-18/bin/clang --target=aarch64-linux-gnu -c "$MU/BootShim/BootShim.S" \
    -o "$OUT/shim-$BASE.elf" -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE="$BASE" -DFD_SIZE="$SIZE"
/usr/local/bin/llvm-objcopy -O binary "$OUT/shim-$BASE.elf" "$OUT/shim-$BASE.bin"
cat "$OUT/shim-$BASE.bin" "$FD" > "$OUT/kernel-$BASE"
/root/bin/python3 "$MU/Resources/Scripts/mkbootimg.py" \
    --kernel "$OUT/kernel-$BASE" --ramdisk "$MU/Resources/ramdisk" \
    --header_version 1 -o "$OUT/Mu-$BASE.img"
echo "$OUT/Mu-$BASE.img $(stat -c %s "$OUT/Mu-$BASE.img")"
