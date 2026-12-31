#!/bin/bash
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
U="$T/build/native-ufs"
echo "== compile command =="
/root/bin/python3 - <<'PY'
import json, pathlib
p = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/build/native-ufs/compile-command.json')
try:
    data = json.loads(p.read_text())
except Exception as exc:
    print('cannot read:', exc); raise SystemExit
cmd = data.get('command') if isinstance(data, dict) else data
print('cwd:', data.get('directory') if isinstance(data, dict) else '?')
print(' '.join(map(str, cmd))[:400])
PY
echo "== the macro around line 828 =="
grep -rn 'xnu_types_compatible' "$T"/drivers/NativeUfs/*.h "$T/.cache/xnu-work/osfmk/*.h" 2>/dev/null | head -5
grep -rn -B3 -A3 'xnu_types_compatible' "$T/.cache/xnu-work/osfmk/kern/*.h" 2>/dev/null | head -20
