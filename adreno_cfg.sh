#!/bin/bash
for f in /root/UniXNU-redwood/configs/*.config /root/unixnu-sm7325-common/configs/*.config; do
  [ -f "$f" ] || continue
  if grep -qi adreno "$f"; then
    echo "== $f"
    grep -in adreno "$f" | cut -c1-160 | head -4
  fi
done
echo "== xnu-work makefile rule source =="
grep -rn 'libAdreno6xx.a' /root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/Makefile 2>/dev/null | cut -c1-160 | head -3
