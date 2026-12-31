#!/bin/bash
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cd /root/llvm-rel-src/llvm-project || exit 1
setsid nohup ninja -C build -j6 install-clang > /tmp/llvm-guard.log 2>&1 < /dev/null &
sleep 100
tail -3 /tmp/llvm-guard.log
ls -l /root/llvm-rel/bin/clang 2>/dev/null
