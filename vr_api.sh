#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== verified_root.h =="
sed -n '1,40p' "$T/kits/VerifiedRoot/include/verified_root.h"
echo "== NativeUfs.cpp references =="
grep -n 'verified\|VerifiedBlock\|policy' "$T/drivers/NativeUfs/NativeUfs.cpp" | head -20
