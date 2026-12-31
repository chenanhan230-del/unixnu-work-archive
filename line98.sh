#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== NativeUfs.cpp around the crashing line 98 =="
sed -n '88,112p' "$T/drivers/NativeUfs/NativeUfs.cpp"
echo "== the macro definition with the trait =="
grep -rn 'xnu_types_compatible' "$T/drivers/NativeUfs/"*.h | head -5
