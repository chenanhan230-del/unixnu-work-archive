#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
F="$T/scripts/build-native-storage-bindings.py"
sed -n '60,100p' "$F"
