#!/bin/bash
echo "== ninja/cc1 processes =="
pgrep -af 'ninja|cc1plus|clang-24' | head -5
echo "== llvm build log tail =="
tail -3 /tmp/llvm-rel.log 2>/dev/null
echo "== build dir state =="
ls /root/llvm-rel-src/llvm-project/build 2>/dev/null | head -5
ls -l /root/llvm-rel/bin/clang 2>/dev/null || echo "no release clang yet"
echo "== uptime =="
uptime
