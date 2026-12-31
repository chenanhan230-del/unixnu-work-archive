#!/bin/bash
cd /root/UniXNU || exit 1
echo "== files mentioning Silicium or --uefi =="
grep -rln 'Silicium' --include=*.py --include=*.md --include=*.toml . 2>/dev/null | grep -v '^./out/' | head -10
echo "== uefi option handling =="
grep -rn 'uefi' scripts/unixnu/*.py | grep -iE 'dir|checkout|need|error' | head -10
