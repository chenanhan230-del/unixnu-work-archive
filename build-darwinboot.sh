#!/bin/bash
# Build DarwinBoot.efi standalone with EDK2 (Mu_Basecore feed) + the device repo package.
set -eu
EDK2=/root/UniXNU/out/feeds/mu_basecore-8f10084c
WS=/root/dboot-build
mkdir -p "$WS/Build/Conf"
for f in target tools_def build_rule; do
  [ -f "$WS/Build/Conf/$f.txt" ] || cp "$EDK2/BaseTools/Conf/$f.template" "$WS/Build/Conf/$f.txt"
done
export WORKSPACE="$WS"
export PACKAGES_PATH="/root/UniXNU-redwood/drivers/DarwinBoot:/root/UniXNU/package:$EDK2"
export EDK_TOOLS_PATH="$EDK2/BaseTools"
export CONF_PATH="$WS/Build/Conf"
export PYTHON_COMMAND=python3
export PATH="$EDK_TOOLS_PATH/BinWrappers/PosixLike:$EDK_TOOLS_PATH/Source/C/bin:/usr/lib/llvm-18/bin:/root/bin:/usr/local/bin:/usr/bin:/bin"
cd /root/UniXNU-redwood/drivers/DarwinBoot
exec build -p DarwinBootPkg/DarwinBoot.dsc -a AARCH64 -t CLANGPDB -b DEBUG -n "$(nproc)"
