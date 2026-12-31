#!/bin/bash
# One-shot: rebuild the Adreno6xx archive in Darwin format, relink the kernel, rebuild the payload.
#
# Why each step is here:
#   * build-adreno6xx.py emits build/adreno6xx/libAdreno6xx.a with GNU ar, and ld64 rejects that
#     ("unknown-unsupported file format") until the archive is re-created in Darwin format
#     (#1/<len> member names + __.SYMDEF), which is what llvm-ar --format=darwin writes.
#   * the kernel links it only if it sits at build/native-adreno/libNativeAdreno.a (the branch in
#     scripts/build-xnu-4k-baseline.sh links on the archive's presence).
#   * build-bringup-stub.sh must not stub native_adreno_* while this archive is present, otherwise
#     the link fails with 8 duplicate symbols (patch-bringup-stub-adreno.py handles that).
set -euo pipefail
TREE=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
REPO=/root/UniXNU-redwood
export PATH=/root/bin/objcopy-shim:$PATH
export CCC_OVERRIDE_OPTIONS="# +-Wno-missing-designated-field-initializers +-Wno-unused-but-set-global"
cd "$REPO"
echo "== archive build $(date +%T)"
python3 scripts/build-adreno6xx.py \
    --tree "$TREE" \
    --driver "$REPO/drivers/Adreno6xx" \
    --package "$REPO/package" \
    --layout "$REPO/.cache/firmware/redwood-inputs/bindings/kernel.json"
echo "== convert to Darwin format"
rm -rf /root/adreno-archive-fix
mkdir -p /root/adreno-archive-fix/x
( cd /root/adreno-archive-fix/x && ar x "$TREE/build/adreno6xx/libAdreno6xx.a" \
  && llvm-ar --format=darwin rcs /root/adreno-archive-fix/libNativeAdreno.a *.o )
cp /root/adreno-archive-fix/libNativeAdreno.a "$TREE/build/native-adreno/libNativeAdreno.a"
echo "== a6xx_start in archive: $(llvm-nm "$TREE/build/native-adreno/libNativeAdreno.a" | grep -c ' T _native_adreno_a6xx_start')"
echo "== kernel build $(date +%T)"
export PATH=/root/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/root/.local/bin
export HOST_OS_VERSION=14.0 BUILD_DSYM=0 UNIXNU_CROSS_CLANG=/root/llvm-rel/bin/clang UNIXNU_HOST_OS_VERSION=14.0
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
cd /root/UniXNU
"$PY" ./unixnu build kernel -D ../UniXNU-redwood
echo "== payload build $(date +%T)"
bash /root/build-payload.sh
echo "BUILD_ALL_OK $(date +%T)"
