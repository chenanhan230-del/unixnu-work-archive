#!/bin/bash
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/kretry.sh')
lines = p.read_text().splitlines()
out = []
for l in lines:
    if l.startswith('export UNIXNU_CROSS_CLANG='):
        out.append('#' + l)
    else:
        out.append(l)
p.write_text('\n'.join(out) + '\n')
print('cross clang override disabled')
PY
head -6 /root/kretry.sh
