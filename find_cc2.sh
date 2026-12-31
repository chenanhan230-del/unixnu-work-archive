#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
F="$T/scripts/build-arm-driver.py"
echo "== compiler invocation in build-arm-driver.py =="
grep -n 'clang\|xcrun\|CC\|compiler' "$F" | head -20
echo "== how it runs commands =="
grep -n 'def run\|subprocess' "$F" | head -10
