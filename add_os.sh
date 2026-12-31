#!/bin/bash
F=/root/UniXNU/scripts/build-arm-driver.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if '\nimport os\n' in s:
    print('os already imported')
else:
    s = s.replace('\nimport subprocess\n', '\nimport os\nimport subprocess\n', 1)
    io.open(p, 'w', encoding='utf-8').write(s)
    print('import os added')
PY
head -8 "$F"
