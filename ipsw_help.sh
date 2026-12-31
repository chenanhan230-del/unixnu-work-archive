#!/bin/bash
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
cd /root/UniXNU || exit 1
"$PY" ./unixnu ipsw -D ../UniXNU-redwood --help 2>&1 | sed -n '1,30p'
