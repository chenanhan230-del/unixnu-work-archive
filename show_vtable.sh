#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
sed -n '95,140p' "$T/scripts/build-native-storage-bindings.py"
