#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== where is the enum defined =="
grep -rn 'ArmSmmu4KShareabilityNonShareable' "$T/drivers" "$T/kits" 2>/dev/null | head -6
echo "== what adreno6xx includes =="
grep -n 'include' "$T/drivers/Adreno6xx/NativeAdrenoSmmuContext.cpp" | head -8
echo "== compile flags the adreno6xx script uses =="
grep -n '"-I"\|include' "$T/scripts/build-adreno6xx.py" | head -12
