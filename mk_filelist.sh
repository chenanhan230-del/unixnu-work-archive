#!/bin/bash
# Rebuild OBJ/link.filelist from every object the tree has compiled. xnu_symbols.py only reads symbol names
# out of it, so the superset of the link inputs is exactly what the archive builders need.
set -eu
O=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837
OUT="$O/link.filelist"
TMP="/tmp/link-filelist.tmp"

find "$O" -name '*.o' ! -path '*/SETUP/*' | sort > "$TMP"
mv "$TMP" "$OUT"
echo "objects: $(wc -l < "$OUT")"
grep -c osfmk "$OUT" || true
