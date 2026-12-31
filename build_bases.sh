#!/bin/bash
# Build raw shim+FD images for several candidate firmware-volume addresses.
set -eu
for base in 0x9FC00000 0x9FE00000 0x90000000; do
    /root/pack_base.sh "$base"
done
ls -l /root/uefi-work/redwood-boot/Mu-0x*.img
cp /root/uefi-work/redwood-boot/Mu-0x*.img '/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/'
echo copied
