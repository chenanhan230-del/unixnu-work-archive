#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
before = t
t = t.replace('  "component:NativeRamBlock",\n', '')
if t != before:
    b.write_text(t)
    print('archives: component:NativeRamBlock removed')
else:
    print('entry not found')
PY
grep -c 'NativeRamBlock' /root/UniXNU-redwood/board.toml || true
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
