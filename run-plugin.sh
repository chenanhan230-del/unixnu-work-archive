#!/bin/bash
cd /root/UniXNU || exit 1
export HOME=/root
export PATH=/root/.cargo/bin:/usr/lib/llvm-18/bin:/root/UniXNU/.cache/mesa-tools/bin:/root/bin:/usr/local/bin:/usr/bin:/bin
export UNIXNU_SDKROOT=/root/theos/sdks/iPhoneOS16.5.sdk
export XNU_TOOLCHAIN_BIN=/usr/lib/llvm-18/bin
python3 scripts/build-adreno-metal-plugin.py --target ios --no-replay
echo "EXIT=$?"
