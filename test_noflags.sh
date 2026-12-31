#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/UniXNU/scripts/unixnu/kernel.py')
s = io.open(p, encoding='utf-8').read()
if 'UNIXNU_CROSS_EXTRA' in s:
    print('already overridable'); raise SystemExit(0)
old = "            'CROSS_EXTRA_FLAGS': '-march=armv8.2-a+crypto+fp16+dotprod -mllvm -disable-atexit-based-global-dtor-lowering',"
new = ("            'CROSS_EXTRA_FLAGS': os.environ.get(\n"
       "                'UNIXNU_CROSS_EXTRA',\n"
       "                '-march=armv8.2-a+crypto+fp16+dotprod -mllvm -disable-atexit-based-global-dtor-lowering'),")
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('kernel.py: CROSS_EXTRA_FLAGS overridable via UNIXNU_CROSS_EXTRA')
PY
python3 -c "import ast,io;ast.parse(io.open('/root/UniXNU/scripts/unixnu/kernel.py',encoding='utf-8').read());print('syntax ok')"
# test without the extra flags
sed -i 's#^export HOST_OS_VERSION=14.0$#export HOST_OS_VERSION=14.0\nexport UNIXNU_CROSS_EXTRA=""#' /root/kretry.sh
grep -n 'UNIXNU_CROSS_EXTRA' /root/kretry.sh
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 105
/root/ktail.sh /tmp/k1.log 6
