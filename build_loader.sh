#!/bin/bash
set -eu
export PATH=/usr/lib/llvm-18/bin:/usr/local/bin:/usr/bin:/bin
cd "/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnuloader"
if [ ! -f identity.h ]; then
  if [ -f /root/ipsw/iPhone10,3,iPhone10,6_16.5_20F66_Restore.ipsw ]; then
    bash mkidentity.sh /root/ipsw/iPhone10,3,iPhone10,6_16.5_20F66_Restore.ipsw || \
      PLACEHOLDER=1 bash mkidentity.sh --placeholder
  else
    PLACEHOLDER=1 bash mkidentity.sh --placeholder
  fi
fi
ls -l identity.h
bash build.sh 2>&1 | tail -6
