#!/bin/bash
python3 - <<'PY'
import json, pathlib
p = pathlib.Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/bindings/kernel.json')
p.write_text(json.dumps({"slide": -0x1000000}, indent=2) + '\n')
print(p.read_text())
PY
