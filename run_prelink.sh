#!/bin/bash
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/root/.local/bin
export HOST_OS_VERSION=14.0
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
cd /root/UniXNU || exit 1
setsid nohup "$PY" ./unixnu build prelink -D ../UniXNU-redwood > /tmp/prelink.log 2>&1 < /dev/null &
sleep 60
tail -n 20 /tmp/prelink.log
