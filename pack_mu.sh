#!/bin/bash
# Pack Mu-Silicium's UEFI for redwood the way build_uefi.py does: BootShim + firmware volume, mkbootimg.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
mkdir -p "$OUT"
cd "$MU"

FD=/root/uefi-work/Mu-Silicium/Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd
if [ ! -f "$FD" ]; then
    FD=/root/uefi-work/Mu-Silicium/Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd
fi
[ -f "$FD" ] || { echo "no firmware volume found"; exit 1; }
ls -l "$FD"

CLANG=/usr/lib/llvm-18/bin/clang
OBJCOPY=/usr/local/bin/llvm-objcopy
$CLANG --target=aarch64-linux-gnu -c BootShim/BootShim.S -o "$OUT/BootShim.elf" \
    -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE=0x9fd00000 -DFD_SIZE=0x200000
$OBJCOPY -O binary "$OUT/BootShim.elf" "$OUT/BootShim.bin"
ls -l "$OUT/BootShim.bin"

cat "$OUT/BootShim.bin" "$FD" > "$OUT/kernel"

/root/bin/python3 Resources/Scripts/mkbootimg.py \
    --kernel "$OUT/kernel" \
    --ramdisk Resources/ramdisk \
    --base 0x10000000 --kernel_offset 0x8000 --ramdisk_offset 0x1000000 \
    --tags_offset 0x100 --pagesize 2048 --header_version 1 \
    -o "$OUT/Mu-redwood.img"
ls -l "$OUT/Mu-redwood.img"
