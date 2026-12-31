#!/bin/bash
C=/root/UniXNU-redwood/configs/redwood_defconfig
python3 - "$C" <<'PY'
import io, sys, re
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
before = s
s = s.replace(' -Wl,-force_load,{tree}/build/adreno6xx/libAdreno6xx.a', '')
if s != before:
    io.open(p, 'w', encoding='utf-8').write(s)
    print('defconfig: adreno6xx archive dropped from the link')
else:
    print('defconfig: adreno6xx entry not present')
PY
grep -n 'EXTRA_LD_ARCHIVES' "$C" | cut -c1-260
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 105
/root/ktail_kernel.sh 2>/dev/null | tail -8
