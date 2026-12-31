#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
echo "== who writes bindings/kernel.json =="
grep -rln 'kernel.json' "$T/scripts" 2>/dev/null | head -8
echo "== references =="
grep -rn 'bindings/kernel.json' "$T/scripts" 2>/dev/null | head -8
echo "== does inspect-ipsw / inspect-target-prelink write it? =="
grep -n 'kernel.json\|bindings' "$T/scripts/inspect-target-prelink.py" 2>/dev/null | head -6
