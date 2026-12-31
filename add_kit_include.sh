#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/UniXNU/scripts/build-arm-driver.py')
s = io.open(p, encoding='utf-8').read()
if 'UNIXNU_ARCHIVE_INCLUDES' in s:
    print('already patched'); raise SystemExit(0)
old = "    command = kept\n"
new = ("    command = kept\n"
       "    extra_includes = os.environ.get('UNIXNU_ARCHIVE_INCLUDES')\n"
       "    if extra_includes:\n"
       "        for directory in extra_includes.split(':'):\n"
       "            if directory:\n"
       "                command[1:1] = ['-I', directory]\n")
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: UNIXNU_ARCHIVE_INCLUDES')
PY
python3 -c "import ast,io;ast.parse(io.open('/root/UniXNU/scripts/build-arm-driver.py',encoding='utf-8').read());print('syntax ok')"
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/UniXNU-redwood/scripts/build-native-ufs.sh')
s = p.read_text()
if 'UNIXNU_ARCHIVE_INCLUDES' in s:
    print('wrapper already sets includes')
else:
    s = s.replace('export UNIXNU_ARCHIVE_CLANG=${UNIXNU_ARCHIVE_CLANG:-/usr/lib/llvm-18/bin/clang}',
                  'export UNIXNU_ARCHIVE_CLANG=${UNIXNU_ARCHIVE_CLANG:-/usr/lib/llvm-18/bin/clang}\n'
                  'export UNIXNU_ARCHIVE_INCLUDES="$(cd "$(dirname "$0")/.." && pwd)/kits/VerifiedRoot/include"')
    p.write_text(s)
    print('wrapper sets the kit include')
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 105
/root/ktail.sh /tmp/k1.log 8
