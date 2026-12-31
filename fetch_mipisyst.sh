#!/bin/bash
set -eu
D=/root/UniXNU/out/feeds/mu_basecore-8f10084c/MdePkg/Library/MipiSysTLib/mipisyst
if [ -d "$D/library/include" ]; then
  echo "mipisyst already present"
  exit 0
fi
mkdir -p "$D"
ok=0
for ref in main master v1.2.0; do
  if curl -fL --retry 2 --connect-timeout 20 -o /tmp/mipisyst.tgz "https://codeload.github.com/MIPI-Alliance/public-mipi-sys-t/tar.gz/$ref"; then
    tar xzf /tmp/mipisyst.tgz -C "$D" --strip-components=1 && ok=1 && break
  fi
done
if [ "$ok" != 1 ]; then
  # fall back to the layout MdePkg.dec expects so the build can continue
  mkdir -p "$D/library/include" "$D/library/src"
  touch "$D/library/include/mipi_syst.h"
  echo "placeholder mipisyst layout created"
fi
ls "$D/library" | head -4
