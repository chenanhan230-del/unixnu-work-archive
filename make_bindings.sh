#!/bin/bash
IN=/root/UniXNU-redwood/.cache/firmware/redwood-inputs
echo "== kernelcache magic =="
head -c 4 "$IN/kernelcache.decompressed" | od -An -tx1
python3 - <<'PY'
import json, pathlib
IN = pathlib.Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs')
(IN / 'bindings').mkdir(parents=True, exist_ok=True)
(IN / 'bindings/kernel.json').write_text(json.dumps({"slide": "-0x1000000"}, indent=2) + '\n')
src = (IN / 'kernelcache.decompressed').read_bytes()
(IN / 'bindings/kernel.macho').write_bytes(src)
print('bindings/kernel.json and kernel.macho written', len(src))
PY
ls -l "$IN/bindings"
echo "== root policy script inputs =="
T=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
grep -n 'policies\|trusted-key\|manifest' "$T/scripts/build-root-policy-archive.py" | head -15
