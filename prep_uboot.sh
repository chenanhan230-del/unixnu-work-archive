#!/bin/bash
# Unpack U-Boot v2026.07 and put HakiOS's changes and the redwood platform on top.
set -eu
SRC=/tmp/u-boot-src.tar.bz2
DST=/root/uefi-work/u-boot
APPLY="/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/uefi/u-boot"
DEVFILES="/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/devices/redwood/u-boot/files"

if [ ! -d "$DST" ]; then
    mkdir -p "$DST"
    tar xzf "$SRC" -C "$DST" --strip-components=1
    echo "unpacked: $(ls "$DST" | wc -l) entries"
fi

cd "$DST"
if [ ! -f .hakios-applied ]; then
    patch -p1 --batch --forward < "$APPLY/hakios.patch" > /tmp/uboot-patch.log 2>&1 || {
        echo "patch failed"; tail -5 /tmp/uboot-patch.log; exit 1; }
    cp -a "$APPLY/files/." .
    cp -a "$DEVFILES/." .
    touch .hakios-applied
    echo "hakios patch and files applied"
fi
ls configs/hakios_redwood_defconfig
ls cmd/hakios.c
