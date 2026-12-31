#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== objcopy usage in the device scripts =="
grep -rn 'objcopy' "$T/scripts/build-platform-power.py" /root/UniXNU-redwood/scripts/build-platform-power.py 2>/dev/null | head -10
echo "== objcopy tools present =="
for c in llvm-objcopy objcopy llvm-objcopy-18 aarch64-linux-gnu-objcopy; do printf '%-26s %s\n' "$c" "$(command -v $c 2>/dev/null || echo -)"; done
ls /root/unixnu-toolchain/llvm/bin/ 2>/dev/null
