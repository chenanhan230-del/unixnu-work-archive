#!/bin/bash
set -u
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
HOST_OS_VERSION=14.0 CLANG_BIN=/usr/lib/llvm-18/bin/
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
CFG=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/.config
cd /root/UniXNU || exit 1
cp -n "$CFG" /root/config.bak2 || true
python3 /root/patch-noheal.py || { echo "PATCH_FAIL_1"; exit 1; }
echo "PASS1 $(date -Iseconds)"
sed -i 's/^CONFIG_XNU_BUILD_ARCHIVES=y/CONFIG_XNU_BUILD_ARCHIVES=n/' "$CFG"
"$PY" ./unixnu build kernel -D ../UniXNU-redwood > /root/n1.log 2>&1 || { echo PASS1_FAIL; grep -n "error:" out/redwood/ipados-17.7.11-21H461/redwood/logs/kernel.log | head -6; tail -5 /root/n1.log; exit 1; }
echo "PASS1_OK"
echo "PASS2 $(date -Iseconds)"
cp /root/config.bak2 "$CFG"
python3 /root/patch-noheal.py || { echo "PATCH_FAIL_2"; exit 1; }
"$PY" ./unixnu build kernel -D ../UniXNU-redwood > /root/n2.log 2>&1 || { echo PASS2_FAIL; tail -8 /root/n2.log; exit 1; }
K=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho
strings -a "$K" | grep -c NativeRunqHealOff
echo "kernel $(stat -c%s $K) $(sha256sum $K | cut -c1-24) adreno=$(llvm-nm $K | grep -c native_adreno)"
bash /root/build-payload.sh > /root/p7.log 2>&1 || { echo PAYLOAD_FAIL; tail -6 /root/p7.log; exit 1; }
P=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/payload/payload.img
D="/mnt/d/SteamLibrary/工作区/redwood-ios"
cp "$P" "$D/05-fw/payload-noheal-96m.img"
echo "payload $(stat -c%s $P) $(sha256sum $P | cut -c1-24)"
echo "BUILD_ALL_DONE $(date -Iseconds)"
