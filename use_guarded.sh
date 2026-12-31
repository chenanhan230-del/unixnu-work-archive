#!/bin/bash
set -eu
L=/root/unixnu-toolchain/llvm/bin
cp -f /root/llvm-rel/bin/clang-24 "$L/clang-24" && echo "installed guarded clang"
"$L/clang" --version | head -2
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if '"build-native-ufs.sh"' in t:
    t = t.replace('  "build-native-ufs.sh",\n', '  "build-arm-driver.py NativeUfs",\n', 1)
    b.write_text(t)
    print('NativeUfs back on the pinned clang')
else:
    print('entry already plain')
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 95
/root/ktail.sh /tmp/k1.log 6
