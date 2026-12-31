#!/bin/bash
# Build HakiOS's U-Boot for redwood.
set -eu
cd /root/uefi-work/u-boot
export PATH=/usr/bin:/bin:/usr/local/bin:/root/bin
export CROSS_COMPILE=aarch64-linux-gnu-
make hakios_redwood_defconfig > /tmp/uboot-defconfig.log 2>&1
make -j"$(nproc)" > /tmp/uboot-build.log 2>&1
ls -l u-boot.bin
echo "build ok"
