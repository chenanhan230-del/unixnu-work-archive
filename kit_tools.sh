#!/bin/bash
D=/root/UniXNU-redwood
echo "== kit tools =="
find "$D/kits" -maxdepth 3 -name '*.py' 2>/dev/null | head -20
echo "== board.toml prelink block =="
sed -n '75,95p' "$D/board.toml"
echo "== grep kernelcache->json in kits =="
grep -rln 'kernel.json\|kernelcache' "$D/kits" 2>/dev/null | head -10
