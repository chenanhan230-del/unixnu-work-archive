#!/bin/bash
set -eu
cd /root/UniXNU
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
export HOST_OS_VERSION=14.0
export CLANG_BIN=/usr/lib/llvm-18/bin/
TRUSTDIR=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/trust
TRUST=$TRUSTDIR/metal2.bundle
python3 scripts/trust-append-module.py "$TRUSTDIR/original-static-system.bundle" "$TRUST" b958ea85d56483cc5b8c9797a01ae20464180625 8e3e520f7e405c5200ad9d1c89d737045446f4a0 13f6ce124dd001062da6fea232406be241f850bf
GPU_ADDON=/root/UniXNU/build/gpu-addon.bin; [ -f "$GPU_ADDON" ] || GPU_ADDON=
python3 ./unixnu build payload -D ../UniXNU-redwood --uefi /root/uefi-work/Mu-Silicium --owner-trust-cache "$TRUST" ${GPU_ADDON:+--gpu-addon "$GPU_ADDON"}
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img').read_bytes()
for name, h in [('metal','b958ea85d56483cc5b8c9797a01ae20464180625'), ('vulkan','8e3e520f7e405c5200ad9d1c89d737045446f4a0'), ('probe','13f6ce124dd001062da6fea232406be241f850bf')]:
    print(name, p.count(bytes.fromhex(h)))
PY
sha256sum /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img
echo METAL2_DONE
