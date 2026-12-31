#!/bin/bash
install -m 755 "/mnt/d/SteamLibrary/工作区/tmp/objcopy_shim" /root/bin/llvm-objcopy && echo "shim installed at /root/bin/llvm-objcopy"
command -v llvm-objcopy 2>/dev/null || true
PATH=/root/bin:$PATH command -v llvm-objcopy
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 105
/root/ktail.sh /tmp/k1.log 6
