#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== kit dir =="
ls "$T/kits" 2>/dev/null
echo "== ArmSmmu4K contents =="
find "$T/kits/ArmSmmu4K" -maxdepth 2 -type f 2>/dev/null | head -10
echo "== grep Shareability anywhere in kits/drivers =="
grep -rn 'Shareability' "$T/kits" "$T/drivers" 2>/dev/null | head -8
