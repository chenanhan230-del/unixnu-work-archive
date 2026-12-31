#!/bin/bash
IN=/root/UniXNU-redwood/.cache/firmware/redwood-inputs
cp "/mnt/d/SteamLibrary/工作区/tmp/prepare-kernel-bindings.py" /root/UniXNU-redwood/scripts/prepare-kernel-bindings.py
/root/bin/python3 /root/UniXNU-redwood/scripts/prepare-kernel-bindings.py \
  --kernelcache "$IN/kernelcache.decompressed" \
  --output "$IN/bindings/kernel.json"
echo "== result =="
head -c 300 "$IN/bindings/kernel.json"; echo
