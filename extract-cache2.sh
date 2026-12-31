#!/bin/bash
exec > /root/cache-ex.out 2>&1
set -x
mkdir -p /root/ipsw/x /root/ipsw/cache76034
7z e -y -o/root/ipsw/x /root/ipsw/iPad7,1_17.7.11_21H461_Restore.ipsw 044-76034-038.dmg
ls -l /root/ipsw/x
7z x -y -o/root/ipsw/cache76034 /root/ipsw/x/044-76034-038.dmg
find /root/ipsw/cache76034 -name 'dyld_shared_cache*' | head -30
echo CACHE_EX_DONE