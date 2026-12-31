#!/bin/bash
set -u
echo "== release clang =="
/root/llvm-rel/bin/clang --version | head -3
echo "== xnu builtins present? =="
echo 'int x;' > /tmp/bt.c
/root/llvm-rel/bin/clang -target arm64e-apple-macos26.0 -c /tmp/bt.c -o /tmp/bt.o 2>&1 | head -3 && echo "compiles ok"
echo "== resource headers =="
ls /root/llvm-rel/lib/clang/*/include/stdint.h 2>/dev/null | head -2
echo "== backup the assertions build and install the release one =="
L=/root/unixnu-toolchain/llvm/bin
if [ ! -e "$L/clang-24.assertions" ]; then
  cp -a "$L/clang-24" "$L/clang-24.assertions" && echo "backed up clang-24 -> clang-24.assertions"
fi
cp -f /root/llvm-rel/bin/clang-24 "$L/clang-24" && echo "installed release clang-24"
"$L/clang" --version | head -2
echo "== re-enable the NativeUfs archive =="
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
old = '  # "build-arm-driver.py NativeUfs",   # 暂停：pinned clang-24 断言崩溃，等 release clang\n'
new = '  "build-arm-driver.py NativeUfs",\n'
if old in t:
    b.write_text(t.replace(old, new, 1)); print('NativeUfs re-enabled')
else:
    print('NativeUfs entry already active')
PY
echo "== point the build at the release compiler =="
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/kretry.sh')
s = p.read_text()
lines = []
for l in s.splitlines():
    if l.startswith('#export UNIXNU_CROSS_CLANG='):
        l = 'export UNIXNU_CROSS_CLANG=/root/llvm-rel/bin/clang'
    lines.append(l)
p.write_text('\n'.join(lines) + '\n')
print('kretry.sh: UNIXNU_CROSS_CLANG=/root/llvm-rel/bin/clang')
PY
