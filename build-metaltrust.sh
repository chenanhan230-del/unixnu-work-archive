#!/bin/bash
set -eu
cd /root/UniXNU
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
export HOST_OS_VERSION=14.0
export CLANG_BIN=/usr/lib/llvm-18/bin/
TRUST=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/trust/metal-static-system.bundle
GPU_ADDON=/root/UniXNU/build/gpu-addon.bin; [ -f "$GPU_ADDON" ] || GPU_ADDON=
python3 ./unixnu build payload -D ../UniXNU-redwood --uefi /root/uefi-work/Mu-Silicium --owner-trust-cache "$TRUST" ${GPU_ADDON:+--gpu-addon "$GPU_ADDON"}
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img').read_bytes()
print('metal', p.count(bytes.fromhex('d481b415f1255057a3b8874b67124cd267a99e62')))
print('vulkan', p.count(bytes.fromhex('6a120b72c0ed7e16c2f66bb33cdcc9aaffdaf2b2')))
print('bytes', len(p))
PY
sha256sum /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img
echo METALTRUST_DONE
