#!/bin/bash
F=/root/UniXNU/scripts/unixnu/kernel.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = "'CROSS_CLANG': str(toolchain / 'llvm/bin/clang')"
new = "'CROSS_CLANG': os.environ.get('UNIXNU_CROSS_CLANG', str(toolchain / 'llvm/bin/clang'))"
if old not in s:
    print('already patched or anchor missing'); raise SystemExit(0)
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('kernel.py: CROSS_CLANG overridable via UNIXNU_CROSS_CLANG')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
# try LLVM 18 for the archive step
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/kretry.sh')
s = p.read_text()
if 'UNIXNU_CROSS_CLANG' not in s:
    s = s.replace('export HOST_OS_VERSION=14.0',
                  'export HOST_OS_VERSION=14.0\nexport UNIXNU_CROSS_CLANG=/usr/lib/llvm-18/bin/clang', 1)
    p.write_text(s)
    print('kretry.sh: UNIXNU_CROSS_CLANG=/usr/lib/llvm-18/bin/clang')
else:
    print('kretry.sh already set')
PY
