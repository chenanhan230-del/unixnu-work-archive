#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-software-display.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = """    report["source_sha256"] = {
        str(Path(source).resolve().relative_to(base)): hashlib.sha256(Path(source).read_bytes()).hexdigest()
        for source in components
    }"""
new = """    recorded = {}
    for source in components:
        try:
            relative = str(Path(source).resolve().relative_to(base))
        except ValueError:
            continue                     # sources living in the device repository are not tree paths
        recorded[relative] = hashlib.sha256(Path(source).read_bytes()).hexdigest()
    report["source_sha256"] = recorded"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: skip sources outside the tree')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
