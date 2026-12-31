#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== link filelist =="
ls -l "$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/link.filelist" 2>/dev/null || echo "missing"
echo "== compile record =="
ls -l "$T/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/startup.o.json" 2>/dev/null || echo "missing"
echo "== tolerance check in kernel.py =="
grep -n -A 4 'except Error:' /root/UniXNU/scripts/unixnu/kernel.py | head -12
