#!/bin/bash
# Rebuild the boot payload volume (T733ESP) with the payload-resident DarwinBoot.
#
# --trust-cache is NOT optional: without it DarwinBoot hands the kernel no trust
# cache, XNU never logs "attempting to load 2 external trust cache modules", and
# AMFI falls back to CoreTrust policy, rejecting the adhoc launchd/dyld with
# "unsuitable CT policy 0" (then the watchdog policy panics on the SIGKILL of
# pid 1).  original-static-system.bundle is the wrap-trustcache.py container of
# StaticTrustCache + Cryptex1,SystemTrustCache: 2 modules, 2478 + 76 entries.
set -eu
cd /root/UniXNU
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
export HOST_OS_VERSION=14.0
export CLANG_BIN=/usr/lib/llvm-18/bin/
TRUST=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/trust/original-static-system.bundle
# The GPU addon travels in the payload when it has been built (make-gpu-addon.py).
GPU_ADDON=/root/UniXNU/build/gpu-addon.bin; [ -f "$GPU_ADDON" ] || GPU_ADDON=
[ -f "$TRUST" ] || { echo "trust cache missing: $TRUST" >&2; exit 1; }
exec python3 ./unixnu build payload -D ../UniXNU-redwood --uefi /root/uefi-work/Mu-Silicium --trust-cache "$TRUST" \
    ${GPU_ADDON:+--gpu-addon "$GPU_ADDON"}
