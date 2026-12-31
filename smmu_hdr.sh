#!/bin/bash
echo "== Shareability symbols in the core ArmSmmu4K kit =="
grep -rn 'Shareability' /root/UniXNU/kits/ArmSmmu4K 2>/dev/null | head -8
echo "== headers there =="
ls /root/UniXNU/kits/ArmSmmu4K/*.h 2>/dev/null | head
echo "== what the adreno context header includes =="
sed -n '1,12p' /root/UniXNU-redwood/drivers/Adreno6xx/NativeAdrenoSmmuContext.h
