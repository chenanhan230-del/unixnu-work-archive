#!/bin/bash
/root/bin/python3 - <<'PY'
import plistlib, struct
p='/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed'
d=open(p,'rb').read()
n=struct.unpack_from('<I',d,16)[0]; off=32; info=None
for _ in range(n):
    cmd,size=struct.unpack_from('<II',d,off)
    if cmd==0x19:
        name=d[off+8:off+24].split(b'\0')[0].decode('utf-8','replace')
        if name=='__PRELINK_INFO':
            vmaddr,vmsize,fileoff,filesize=struct.unpack_from('<QQQQ',d,off+24)
            info=d[fileoff:fileoff+filesize]
    off+=size
print('prelink info bytes:', len(info) if info else 0)
if info:
    start = info.find(b'<?xml')
    pl = plistlib.loads(info[start:info.rfind(b'</plist>')+8])
    keys = list(pl.keys())
    print('plist keys:', keys[:4])
    entries = pl.get('_PrelinkInfoDictionary') or []
    print('kext entries:', len(entries))
    if entries:
        e = entries[0]
        interesting = [k for k in e.keys() if 'Addr' in k or 'Size' in k or 'Identifier' in k]
        print('sample kext:', e.get('CFBundleIdentifier'))
        for k in interesting[:8]:
            print('   ', k, '=', e[k])
PY
