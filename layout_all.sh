#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
for f in build-software-display.py build-platform-power.py build-touch-input.py build-arm-driver.py build-adreno6xx.py; do
  echo "=== $f ==="
  grep -n -A 3 'layout.read_text()\|json.loads(args.layout\|args.layout.read_text' "$T/scripts/$f" 2>/dev/null | head -12
done
