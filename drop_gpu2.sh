#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if '  "build-adreno6xx.py --tree .",\n' in t:
    t = t.replace('  "build-adreno6xx.py --tree .",\n', '')
    b.write_text(t)
    print('adreno6xx archive entry removed')
else:
    print('entry not found')
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 8
