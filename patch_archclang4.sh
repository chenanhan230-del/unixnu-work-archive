#!/bin/bash
F=/root/UniXNU/scripts/build-arm-driver.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'CCC_OVERRIDE_OPTIONS' in s:
    print('already patched'); raise SystemExit(0)
old = "swap = os.environ.get('UNIXNU_ARCHIVE_CLANG')\nif swap:\n"
new = ("swap = os.environ.get('UNIXNU_ARCHIVE_CLANG')\nif swap:\n"
       "    # the driver appends these through CCC_OVERRIDE_OPTIONS; upstream clang does not know the names\n"
       "    os.environ.pop('CCC_OVERRIDE_OPTIONS', None)\n")
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: CCC_OVERRIDE_OPTIONS cleared for the swap compiler')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
