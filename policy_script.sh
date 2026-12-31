#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
F="$T/scripts/build-root-policy-archive.py"
grep -n 'add_argument' "$F" | head -10
echo "== what it emits =="
grep -n 'VerifiedBlockPolicy\|write_text\|output /' "$F" | head -12
