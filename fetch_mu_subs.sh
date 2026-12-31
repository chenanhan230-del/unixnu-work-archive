#!/bin/bash
set -eu
MU=/root/uefi-work/Mu-Silicium
fetch() {
  local url="$1" dest="$2" ref="$3"
  [ -f "$dest/.fetched" ] && { echo "$dest already fetched"; return; }
  mkdir -p "$dest"
  if curl -fL --retry 2 --connect-timeout 20 -o /tmp/sub.tgz "$url/tar.gz/$ref"; then
    tar xzf /tmp/sub.tgz -C "$dest" --strip-components=1
    touch "$dest/.fetched"
    echo "fetched $dest ($ref)"
  else
    echo "FAILED $url $ref"
  fi
}
fetch https://codeload.github.com/microsoft/mu_plus "$MU/Common/Mu" release/202608
fetch https://codeload.github.com/microsoft/mu_oem_sample "$MU/Common/Mu_OEM_Sample" release/202608
find "$MU/Common/Mu" -maxdepth 1 -name "Ms*Pkg" -o -maxdepth 1 -name "MfPkg" 2>/dev/null | head -5
