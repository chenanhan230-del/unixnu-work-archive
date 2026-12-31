#!/bin/bash
f=/root/llvm-rel-src/llvm.tar.gz
echo "tarball: $(stat -c %s "$f" 2>/dev/null || echo 0) bytes (expect ~209000000)"
pgrep -af 'curl .*llvm-project' >/dev/null && echo "download still running" || echo "download finished/stopped"
tail -2 /tmp/llvm-rel.log 2>/dev/null || echo "no configure log yet"
pgrep -af ninja | head -3
