#!/bin/bash
# Pack the visible-paint shim with the officially built firmware volume.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
BASE=0x9FC00000
FD="$MU/Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd"
SIZE=$(stat -c %s "$FD")

/usr/lib/llvm-18/bin/clang --target=aarch64-linux-gnu -c /root/shim_paint.S \
    -o "$OUT/shim-paint.elf" -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE="$BASE" -DFD_SIZE="$SIZE"
/usr/local/bin/llvm-objcopy -O binary "$OUT/shim-paint.elf" "$OUT/shim-paint.bin"
cat "$OUT/shim-paint.bin" "$FD" > "$OUT/kernel-paint"
/root/bin/python3 "$MU/Resources/Scripts/mkbootimg.py" \
    --kernel "$OUT/kernel-paint" --ramdisk "$MU/Resources/ramdisk" \
    --header_version 1 -o "$OUT/Mu-paint.img"
cp "$OUT/Mu-paint.img" '/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/'
ls -l "$OUT/shim-paint.bin" "$OUT/Mu-paint.img"
