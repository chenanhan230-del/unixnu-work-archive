#!/bin/bash
# Pack Mu-Silicium's UEFI for redwood exactly as build_uefi.py does:
#   kernel = gzip(BootShim.bin + SILICIUM_UEFI.fd) + redwood.dtb, then mkbootimg.
set -eu
MU=/root/uefi-work/Mu-Silicium
OUT=/root/uefi-work/redwood-boot
MODE=${1:-RELEASE}
mkdir -p "$OUT"

FD="$MU/Build/redwoodPkg/${MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd"
DTB="$MU/Resources/DTBs/redwood.dtb"
[ -f "$FD" ] || { echo "no FD: $FD"; exit 1; }
[ -f "$DTB" ] || { echo "no DTB: $DTB"; exit 1; }

CLANG=/usr/lib/llvm-18/bin/clang
OBJCOPY=/usr/local/bin/llvm-objcopy
$CLANG --target=aarch64-linux-gnu -c "$MU/BootShim/BootShim.S" -o "$OUT/BootShim.elf" \
    -DREQUIRES_KERNEL_HEADER=1 -DFD_BASE=0x9fd00000 -DFD_SIZE=0x200000
$OBJCOPY -O binary "$OUT/BootShim.elf" "$OUT/BootShim.bin"

cat "$OUT/BootShim.bin" "$FD" > "$OUT/shim+fd.bin"
gzip -9 -c "$OUT/shim+fd.bin" > "$OUT/Image.gz"
cat "$OUT/Image.gz" "$DTB" > "$OUT/kernel"

/root/bin/python3 "$MU/Resources/Scripts/mkbootimg.py" \
    --kernel "$OUT/kernel" \
    --ramdisk "$MU/Resources/ramdisk" \
    --header_version 1 \
    -o "$OUT/Mu-redwood.img"
ls -l "$OUT/shim+fd.bin" "$OUT/Image.gz" "$OUT/kernel" "$OUT/Mu-redwood.img"
