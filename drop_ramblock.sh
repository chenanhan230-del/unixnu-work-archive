#!/bin/bash
python3 - <<'PY'
import pathlib, re
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if '"NativeRamBlock"' in t:
    t = t.replace('"NativeRamBlock", ', '').replace(', "NativeRamBlock"', '')
    b.write_text(t)
    print('NativeRamBlock removed from [components] include (bring-up stub path)')
else:
    print('NativeRamBlock not in the include list')
PY
grep -n 'NativeRamBlock' /root/UniXNU-redwood/board.toml || echo "no references left"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
