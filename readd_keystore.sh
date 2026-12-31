#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if '"AppleKeyStoreState"' not in t.split('[device_tree]')[0]:
    t = t.replace('"ArmDTPlatform", "ArmCpu", "DarwinBoot", "NativePrelink",',
                  '"ArmDTPlatform", "ArmCpu", "AppleKeyStoreState", "DarwinBoot", "NativePrelink",', 1)
    print('AppleKeyStoreState re-added to [components]')
if '"component:AppleKeyStoreState"' not in t:
    t = t.replace('  "component:ArmCpu",\n', '  "component:ArmCpu",\n  "component:AppleKeyStoreState",\n', 1)
    print('archives: component:AppleKeyStoreState added')
b.write_text(t)
PY
grep -n 'AppleKeyStoreState' /root/UniXNU-redwood/board.toml | head -4
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
