#!/bin/bash
set -eu
F=/root/UniXNU/out/feeds/mu_basecore-8f10084c
mkdir -p "$F"
if [ ! -d "$F/Common" ] && [ ! -d "$F/MdePkg" ]; then
  tar xzf /tmp/mu.tar.gz -C "$F" --strip-components=1
fi
touch "$F/.unixnu-tarball-cfb93724a06f"
ls "$F" | head -6
echo "members: $(ls "$F" | wc -l)"
