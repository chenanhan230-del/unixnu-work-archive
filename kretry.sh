#!/bin/bash
export PATH=/root/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/root/.local/bin
export HOST_OS_VERSION=14.0
export BUILD_DSYM=0
#export UNIXNU_CROSS_EXTRA=""
#export UNIXNU_ARCHIVE_CLANG=/usr/lib/llvm-18/bin/clang
export UNIXNU_CROSS_CLANG=/root/llvm-rel/bin/clang
export UNIXNU_HOST_OS_VERSION=14.0
PY=/root/.local/share/uv/python/cpython-3.11-linux-x86_64-gnu/bin/python3.11
/root/ensure_xnuasm.sh
cd /root/UniXNU || exit 1
for i in $(seq 1 10); do
  echo "===== attempt $i $(date +%T) ====="
  "$PY" ./unixnu build kernel -D ../UniXNU-redwood >> /tmp/k1.log 2>&1
  rc=$?
  echo "attempt $i exit=$rc"
  if [ $rc -eq 0 ]; then
    echo BUILD_OK
    break
  fi
  recent=$(tail -n 80 /tmp/k1.log)
  if printf '%s' "$recent" | grep -Eq 'git failed|RPC failed|early EOF|GnuTLS|waitpid|TLS packet'; then
    echo "--- network failure, sleep 20 ---"
    sleep 20
  else
    echo "--- non-network failure, stop ---"
    break
  fi
done
echo LOOP_DONE
