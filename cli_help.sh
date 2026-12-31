#!/bin/bash
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
cd /root/UniXNU || exit 1
echo "== unixnu --help =="
"$PY" ./unixnu --help 2>&1 | sed -n '1,40p'
echo "== firmware inputs toml (device) =="
sed -n '1,40p' /root/UniXNU-redwood/package/firmware-inputs.toml
