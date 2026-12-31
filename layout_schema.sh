#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== how consumers read the layout =="
grep -n -A 6 'kernel.json\|json.loads(layout\|load_layout\|--layout' "$T/scripts/build-software-display.py" | head -40
echo "== shared helper? =="
grep -rln 'def load_layout\|def read_layout' "$T/scripts" | head -5
