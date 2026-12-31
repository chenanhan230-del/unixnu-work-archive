#!/bin/bash
python3 - <<'PY'
import io
p = '/root/vtable_probe.py'
s = io.open(p, encoding='utf-8').read()
s = '\n'.join(l for l in s.splitlines() if not l.lstrip().startswith('import numpy as np'))
io.open(p, 'w', encoding='utf-8').write(s)
print('numpy import removed')
PY
/root/bin/python3 /root/vtable_probe.py 2>&1 | head -18
