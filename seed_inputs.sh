#!/bin/bash
set -u
D=/root/UniXNU-redwood
IN=$D/.cache/firmware/redwood-inputs
mkdir -p "$IN/bindings" "$IN/policies"
cp -f /root/UniXNU/out/ipsw/21H461/kernelcache.decompressed "$IN/kernelcache.decompressed"
cp -f /root/UniXNU/out/ipsw/21H461/DeviceTree.j120ap.im4p "$IN/DeviceTree.im4p"
cp -f /root/UniXNU/out/ipsw/21H461/*.trustcache "$IN/"
# point the kernel archives at this device's own inputs instead of the t733 reference kit
sed -i 's#t733-inputs#redwood-inputs#g' "$D/board.toml"
grep -c 'redwood-inputs' "$D/board.toml"
ls -l "$IN"
