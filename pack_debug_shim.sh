#!/bin/bash
# Pack the debug shim (paints red before the copy, green before the jump) with the firmware volume.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
BASE=0x9FC00000
MODE=RELEASE
FD="$MU/Build/redwoodPkg/${MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd"
SIZE=$(stat -c %s "$FD")

/usr/lib/llvm-18/bin/clang --target=aarch64-linux-gnu -c /root/shim_debug.S \
    -o "$OUT/shim-debug.elf" -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE="$BASE" -DFD_SIZE="$SIZE"
/usr/local/bin/llvm-objcopy -O binary "$OUT/shim-debug.elf" "$OUT/shim-debug.bin"
ls -l "$OUT/shim-debug.bin"
cat "$OUT/shim-debug.bin" "$FD" > "$OUT/kernel-debug"
/root/bin/python3 "$MU/Resources/Scripts/mkbootimg.py" \
    --kernel "$OUT/kernel-debug" --ramdisk "$MU/Resources/ramdisk" \
    --header_version 1 -o "$OUT/Mu-debug.img"
ls -l "$OUT/Mu-debug.img"
cp "$OUT/Mu-debug.img" '/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/'
echo copied
