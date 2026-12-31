#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
O="$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837"
echo "== stale generated files mentioning adreno =="
grep -rl 'adreno6xx' "$O" 2>/dev/null | head -5
echo "== removing the generated config makefile so doconf re-runs =="
rm -rf "$O/DEVELOPMENT/Makefile" "$O/Makefile" "$O/machine" 2>/dev/null
rm -f "$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/Makefile" 2>/dev/null
grep -rl 'adreno6xx' "$O" 2>/dev/null | head -3 || echo "clean"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail_kernel.sh 2>/dev/null | tail -6
