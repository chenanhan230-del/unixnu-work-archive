#!/bin/bash
set -eu
SRC=/root/UniXNU/out/feeds/mu_basecore-8f10084c/BaseTools/Source/C/BrotliCompress/brotli
DST=/root/UniXNU/out/feeds/mu_basecore-8f10084c/MdeModulePkg/Library/BrotliCustomDecompressLib/brotli
if [ -f "$DST/c/include/brotli/decode.h" ]; then
  echo "brotli already in MdeModulePkg"
else
  mkdir -p "$DST"
  cp -a "$SRC/." "$DST/"
  echo "copied brotli into MdeModulePkg"
fi
ls "$DST/c/include/brotli" 2>/dev/null | head -3
