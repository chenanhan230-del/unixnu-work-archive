#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
old = '  "build-arm-driver.py NativeUfs",\n'
new = '  # "build-arm-driver.py NativeUfs",   # 暂停：pinned clang-24 断言崩溃，等 release clang\n'
if old in t:
    b.write_text(t.replace(old, new, 1))
    print('board.toml: NativeUfs archive paused')
else:
    print('already paused')
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 8
