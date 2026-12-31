#!/bin/bash
F=/root/UniXNU-redwood/scripts/build-arm-driver.py
[ -f "$F" ] || F=/root/UniXNU/scripts/build-arm-driver.py
echo "patching $F"
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'UNIXNU_ARCHIVE_CLANG' in s:
    print('already patched'); raise SystemExit(0)
anchor = "result = subprocess.run(command, cwd=record['directory']"
assert anchor in s, 'anchor missing'
inject = """# UNIXNU_ARCHIVE_CLANG: the compile record pins the toolchain's clang; when that clang asserts on a
# source, replay the recorded command with another compiler instead.
swap = os.environ.get('UNIXNU_ARCHIVE_CLANG')
if swap:
    command = [swap if ('/llvm/bin/clang' in str(token) or str(token).endswith('/clang-24')) else token
               for token in command]
"""
io.open(p, 'w', encoding='utf-8').write(s.replace(anchor, inject + anchor, 1))
print('patched: UNIXNU_ARCHIVE_CLANG hook')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/kretry.sh')
s = p.read_text()
if 'UNIXNU_ARCHIVE_CLANG' not in s:
    s = s.replace('export HOST_OS_VERSION=14.0',
                  'export HOST_OS_VERSION=14.0\nexport UNIXNU_ARCHIVE_CLANG=/usr/lib/llvm-18/bin/clang', 1)
    p.write_text(s)
    print('kretry.sh: UNIXNU_ARCHIVE_CLANG set')
PY
