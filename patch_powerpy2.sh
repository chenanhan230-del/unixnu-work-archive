#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-platform-power.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = '''    run([
        "xcrun", "ld", "-r", "-o", late, obj,
        "-exported_symbol", "_GLOBAL__sub_I_ShengPlatformPower.cpp",
    ], output, "registration")'''
new = '''    run([
        "xcrun", "ld", "-r", "-o", late, obj,
    ], output, "registration")'''
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: plain relink')
PY
grep -n 'xcrun", "ld", "-r"' "$F"
