#!/bin/bash
python3 - <<'PY'
import io
p = '/root/bisect_flags.py'
s = io.open(p, encoding='utf-8').read()
old = """variants = {"""
new = """variants = {
    'syntax only (no -c)': [t for t in command if t != '-c'] + ['-fsyntax-only'],
    'emit-llvm O0': [t for t in command if t != '-c'] + ['-emit-llvm', '-O0'],"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('added syntax-only and emit-llvm variants')
PY
/root/bin/python3 /root/bisect_flags.py 2>&1 | head -12
