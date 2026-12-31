#!/bin/bash
set -u
D=/root/UniXNU-redwood
# 1. drop the Apple-signed verified-root policy archive for the bring-up build
python3 - <<'PY'
import pathlib, re
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
before = t
t = '\n'.join(l for l in t.splitlines()
              if 'build-root-policy-archive.py' not in l) + '\n'
b.write_text(t)
print('board.toml: removed root policy archive entry' if t != before else 'board.toml: no change')
PY
# 2. turn the verified-root provider off in the defconfig
C=$D/configs/redwood_defconfig
sed -i 's/^CONFIG_XNU_VERIFIED_ROOT_PROVIDER=y/CONFIG_XNU_VERIFIED_ROOT_PROVIDER=n/' "$C"
sed -i '/^CONFIG_XNU_VERIFIED_ROOT_ARCHIVE=/d' "$C"
grep -n 'VERIFIED_ROOT' "$C" || echo "no VERIFIED_ROOT left"
