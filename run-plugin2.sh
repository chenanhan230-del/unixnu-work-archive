#!/bin/bash
cd /root/UniXNU || exit 1
export HOME=/root
export PATH=/root/.cargo/bin:/usr/lib/llvm-18/bin:/root/UniXNU/.cache/mesa-tools/bin:/root/bin:/usr/local/bin:/usr/bin:/bin
export UNIXNU_SDKROOT=/root/theos/sdks/iPhoneOS16.5.sdk
export XNU_TOOLCHAIN_BIN=/usr/lib/llvm-18/bin
# The bridge archive carried debuginfo (222 MB) and ld64.lld hung dead-stripping it; build it without.
export CARGO_PROFILE_RELEASE_DEBUG=0
python3 scripts/build-adreno-metal-bridge.py --target ios || exit 1
python3 scripts/build-adreno-metal-plugin.py --target ios --no-replay
echo "EXIT=$?"
