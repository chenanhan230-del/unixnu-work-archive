#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
for token in ('"Adreno6xx", ', ', "Adreno6xx"', '"AdrenoMetal", ', ', "AdrenoMetal"'):
    t = t.replace(token, '')
if 'build-adreno6xx.py --tree .\n' in t:
    t = t.replace('  "build-adreno6xx.py --tree .",\n', '')
b.write_text(t)
print('Adreno6xx / AdrenoMetal removed for the first boot')
PY
grep -n 'Adreno' /root/UniXNU-redwood/board.toml | head -5 || echo "no Adreno references left"
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
