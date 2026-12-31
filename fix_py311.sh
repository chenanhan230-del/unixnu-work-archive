#!/bin/bash
mkdir -p /root/bin
ln -sfn /root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11 /root/bin/python3
/root/bin/python3 -c 'import sys, tomllib; print("python3 ->", sys.version.split()[0], "tomllib ok")'
# make every build invocation prefer 3.11
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/kretry.sh')
s = p.read_text()
if '/root/bin' not in s:
    s = s.replace('export PATH=/usr/local/sbin:', 'export PATH=/root/bin:/usr/local/sbin:', 1)
    p.write_text(s)
    print('kretry.sh: /root/bin prepended')
else:
    print('kretry.sh already has /root/bin')
PY
head -3 /root/kretry.sh
