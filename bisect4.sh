#!/bin/bash
python3 - <<'PY'
import io
p = '/root/bisect_flags.py'
s = io.open(p, encoding='utf-8').read()
old = """for label, cmd in variants.items():
    cmd = [c for c in cmd if c != '-o' and c != OUT]
    if '-o' in command:
        cmd = cmd + ['-o', OUT]"""
new = """def normalise(cmd):
    out, skip = [], False
    for token in cmd:
        if skip:
            skip = False
            continue
        if token == '-o':
            skip = True
            continue
        out.append(token)
    return out + ['-o', OUT]


for label, cmd in variants.items():
    cmd = normalise(cmd)"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched output handling')
PY
/root/bin/python3 /root/bisect_flags.py 2>&1 | head -25
