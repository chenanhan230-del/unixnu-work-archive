#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== imports of the storage bindings script =="
sed -n '1,25p' "$T/scripts/build-native-storage-bindings.py"
echo "== helper modules available =="
ls "$T/scripts" | grep -iE 'mach|numpy|symbol' | head
