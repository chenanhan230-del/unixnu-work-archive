#!/bin/bash
set -eu
D=/root/UniXNU/out/feeds/mu_basecore-8f10084c/BaseTools/Source/C/BrotliCompress/brotli
if [ -f "$D/c/common/constants.h" ]; then
  echo "brotli already present"
  exit 0
fi
mkdir -p "$D"
for ref in v1.1.0 v1.0.9 master; do
  echo "trying $ref"
  if curl -fL --retry 2 --connect-timeout 20 -o /tmp/brotli.tgz "https://codeload.github.com/google/brotli/tar.gz/$ref"; then
    tar xzf /tmp/brotli.tgz -C "$D" --strip-components=1 && break
  fi
done
ls "$D" | head -5
test -f "$D/c/common/constants.h" && echo "brotli ready"
