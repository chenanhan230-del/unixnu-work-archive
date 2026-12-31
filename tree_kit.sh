#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== tree kit =="
find "$T/kits/VerifiedRoot" -maxdepth 2 -type f 2>/dev/null | head -12
echo "== includes it ships =="
ls "$T/kits/VerifiedRoot/include" 2>/dev/null
