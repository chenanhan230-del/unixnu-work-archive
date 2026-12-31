#!/bin/bash
# Pack the hanging shim: if the phone stays dead, the shim executed; if fastboot comes back at once, it did not.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
BASE=0x9FC00000
FD="$MU/Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd"
SIZE=$(stat -c %s "$FD")

/usr/lib/llvm-18/bin/clang --target=aarch64-linux-gnu -c /root/shim_hang.S \
    -o "$OUT/shim-hang.elf" -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE="$BASE" -DFD_SIZE="$SIZE"
/usr/local/bin/llvm-objcopy -O binary "$OUT/shim-hang.elf" "$OUT/shim-hang.bin"
cat "$OUT/shim-hang.bin" "$FD" > "$OUT/kernel-hang"
/root/bin/python3 "$MU/Resources/Scripts/mkbootimg.py" \
    --kernel "$OUT/kernel-hang" --ramdisk "$MU/Resources/ramdisk" \
    --header_version 1 -o "$OUT/Mu-hang.img"
cp "$OUT/Mu-hang.img" '/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/'
ls -l "$OUT/shim-hang.bin" "$OUT/Mu-hang.img"
