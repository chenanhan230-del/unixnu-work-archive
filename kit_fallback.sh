#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-adreno6xx.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'unixnu-kits-fallback' in s:
    print('already patched'); raise SystemExit(0)
old = '    includes = [driver, tree / "kits/ArmSmmu4K", tree / "kits/AdrenoPM4",'
new = ('    # unixnu-kits-fallback: the tree assembles empty kit directories, so fall back to the checkout kits\n'
       '    fallback = Path(os.environ.get("UNIXNU_KITS_ROOT", "/root/UniXNU/kits"))\n'
       '    includes = [driver, tree / "kits/ArmSmmu4K", fallback / "ArmSmmu4K",\n'
       '                tree / "kits/AdrenoPM4", fallback / "AdrenoPM4",')
assert old in s, 'anchor missing'
s = s.replace(old, new, 1)
if 'import os' not in s.split('def ')[0]:
    s = s.replace('import argparse', 'import argparse\nimport os', 1)
io.open(p, 'w', encoding='utf-8').write(s)
print('patched: kit include fallback')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
