#!/bin/bash
# Rebuild the firmware volume 4 KiB smaller, so shim + volume fits inside a 2 MiB decompression buffer.
set -eu
MU=/root/uefi-work/Mu-Silicium
cd "$MU"
export PATH=/root/bin:/usr/local/bin:/usr/bin:/bin
export CLANG_BIN=/usr/lib/llvm-18/bin/
export WORKSPACE="$MU"
export PACKAGES_PATH="$MU/Platforms/Xiaomi:$MU/Common/Mu:$MU/Common/Mu_OEM_Sample:$MU/Mu_Basecore:$MU/Silicon/Qualcomm:$MU/Silicon/Silicium:$MU/Silicium-ACPI:$MU/Silicium-ACPI/Platforms/Xiaomi:$MU/Silicium-ACPI/Silicon/Qualcomm"
build -p Platforms/Xiaomi/redwoodPkg/redwood.dsc -a AARCH64 -b RELEASE -t CLANGPDB -n 16 \
    -D FD_BASE=0x9fc00000 -D FD_SIZE=0x1ff000 -D FD_BLOCKS=0x1ff -D DEVICE_MODEL=0 \
    > /tmp/fw-small.log 2>&1
tail -3 /tmp/fw-small.log
ls -l Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd
