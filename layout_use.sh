#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== layout usages in build-software-display.py =="
grep -n 'layout' "$T/scripts/build-software-display.py" | head -20
echo "== where symbols come from =="
grep -n 'symbols\[\|symbol(\|lookup' "$T/scripts/build-software-display.py" | head -20
