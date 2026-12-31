#!/bin/bash
echo "== ipsw artifacts =="
ls -l /root/UniXNU/out/ipsw/ 2>/dev/null | head
find /root/UniXNU/out/ipsw -maxdepth 2 -name '*.ipsw' -printf '%s %p\n' 2>/dev/null | head
echo "== segments in the extracted kernelcache =="
/root/bin/python3 - <<'PY'
import struct
p='/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed'
d=open(p,'rb').read()
n=struct.unpack_from('<I',d,16)[0]
off=32
for _ in range(n):
    cmd,size=struct.unpack_from('<II',d,off)
    if cmd==0x19:
        name=d[off+8:off+24].split(b'\0')[0].decode('utf-8','replace')
        vmaddr,vmsize,fileoff,filesize=struct.unpack_from('<QQQQ',d,off+24)
        print(f'  {name:16s} va={vmaddr:#x} size={vmsize:#x} fileoff={fileoff:#x}')
    off+=size
PY
