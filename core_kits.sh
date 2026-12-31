#!/bin/bash
echo "== core UniXNU kits =="
ls /root/UniXNU/kits 2>/dev/null
echo "== ArmSmmu4K in core =="
find /root/UniXNU/kits/ArmSmmu4K -maxdepth 1 2>/dev/null | head -5
echo "== core submodule status (kits) =="
git -C /root/UniXNU submodule status 2>&1 | grep -i 'kit\|smmu\|pm4\|firmware' | head -8
