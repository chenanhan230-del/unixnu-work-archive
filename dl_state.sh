#!/bin/bash
f=/root/llvm-rel-src/llvm.tar.gz
if [ -f "$f" ]; then
  echo "downloaded: $(stat -c %s "$f") bytes"
else
  echo "no tarball yet"
fi
ls -l /tmp/llvm-rel.log 2>/dev/null | head -2
pgrep -af 'curl|ninja|cmake' | head -5
