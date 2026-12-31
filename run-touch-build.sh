#!/bin/bash
cd /root/UniXNU || exit 1
export HOME=/root
export PATH=/root/bin:/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
export HOST_OS_VERSION=14.0
export CLANG_BIN=/usr/lib/llvm-18/bin/
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
"$PY" ./unixnu build kernel -D ../UniXNU-redwood || exit 1
bash /root/build-payload.sh || exit 1
echo TOUCH_DELAYED_OK
