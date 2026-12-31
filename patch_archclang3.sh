#!/bin/bash
F=/root/UniXNU/scripts/build-arm-driver.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = "'-mno-implicit-sme', '-Xclang'}"
new = ("'-mno-implicit-sme', '-Xclang',\n"
       "                  '-Wno-unnecessary-virtual-specifier', '-Wno-missing-designated-field-initializers',\n"
       "                  '-Wno-unused-but-set-global'}")
if old not in s:
    print('anchor missing / already patched'); raise SystemExit(0)
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: apple-only warnings dropped for the swap compiler')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
