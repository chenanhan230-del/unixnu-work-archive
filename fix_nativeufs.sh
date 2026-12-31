#!/bin/bash
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
old = '  "build-arm-driver.py NativeUfs --owner-root --storage-kernel .cache/firmware/redwood-inputs/bindings/kernel.macho --storage-layout .cache/firmware/redwood-inputs/bindings/kernel.json",\n'
new = '  "build-arm-driver.py NativeUfs",\n'
if old in t:
    b.write_text(t.replace(old, new, 1))
    print('board.toml: NativeUfs archive now uses the core script interface')
else:
    print('board.toml: NativeUfs entry not found (already patched?)')
PY
grep -n 'NativeUfs' /root/UniXNU-redwood/board.toml
