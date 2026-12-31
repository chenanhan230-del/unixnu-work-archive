#!/bin/bash
set -eu
cd /root/UniXNU
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
export HOST_OS_VERSION=14.0
export CLANG_BIN=/usr/lib/llvm-18/bin/
TRUST=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/trust/flagsprobe.bundle
GPU_ADDON=/root/UniXNU/build/gpu-addon.bin; [ -f "$GPU_ADDON" ] || GPU_ADDON=
python3 ./unixnu build payload -D ../UniXNU-redwood --uefi /root/uefi-work/Mu-Silicium --owner-trust-cache "$TRUST" ${GPU_ADDON:+--gpu-addon "$GPU_ADDON"}
sha256sum /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img
echo FLAGSPROBE_DONE
