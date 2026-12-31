#!/bin/bash
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/root/.local/bin
export HOST_OS_VERSION=14.0
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
cd /root/UniXNU || exit 1
for i in 1 2 3; do
  echo "===== firmware attempt $i $(date +%T) ====="
  "$PY" ./unixnu build firmware -D ../UniXNU-redwood >> /tmp/fw.log 2>&1
  rc=$?
  echo "attempt $i exit=$rc"
  [ $rc -eq 0 ] && { echo FIRMWARE_OK; break; }
  tail -n 40 /tmp/fw.log | grep -qE 'git failed|RPC failed|early EOF|GnuTLS' && { sleep 15; continue; }
  break
done
echo FW_DONE
