#!/bin/bash
python3 - <<'PY'
import pathlib, re
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
start = t.index('archives = [')
end = t.index(']', start)
block = t[start:end]
print(block)
PY
