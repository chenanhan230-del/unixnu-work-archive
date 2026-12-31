#!/usr/bin/env python3
import json
import subprocess
from pathlib import Path

BASE = Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
record = json.loads((BASE / 'build/native-ufs/compile-command.json').read_text())
if isinstance(record, list) and record and all(isinstance(x, str) for x in record):
    command, cwd = list(record), str(BASE)
else:
    if isinstance(record, list):
        record = record[0]
    command, cwd = [str(x) for x in record['command']], record.get('directory') or str(BASE)

# swap the output object, keep everything else
out, skip = [], False
for token in command:
    if skip:
        skip = False
        continue
    if token == '-o':
        skip = True
        out.append('-o')
        out.append('/tmp/ufs-crash.o')
        continue
    out.append(token)

result = subprocess.run(out, cwd=cwd, capture_output=True, text=True)
print('rc =', result.returncode)
lines = result.stderr.splitlines()
print('== crash report head ==')
for line in lines[:26]:
    print(line[:150])
