#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
sed -n '1,40p' "$T/scripts/import-build-inputs.py"
echo "== help =="
/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11 "$T/scripts/import-build-inputs.py" --help 2>&1 | head -30
