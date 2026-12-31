#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
old = '  "build-arm-driver.py NativeUfs",\n'
new = '  "env UNIXNU_ARCHIVE_CLANG=/usr/lib/llvm-18/bin/clang build-arm-driver.py NativeUfs",\n'
if old in t:
    b.write_text(t.replace(old, new, 1)); print('NativeUfs now uses LLVM 18 for this one archive only')
else:
    print('entry not in the expected form')
PY
grep -n 'NativeUfs' /root/UniXNU-redwood/board.toml
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 105
/root/ktail.sh /tmp/k1.log 8
