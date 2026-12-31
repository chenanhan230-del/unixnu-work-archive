#!/usr/bin/env python3
import sys
sys.path.insert(0, '/root')
import prelink_extents as pe

d = open('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed', 'rb').read()
blob = pe.read_prelink_info(d)
pl = pe.plist_lenient.loads(blob.lstrip())
entries = pl['_PrelinkInfoDictionary']
target = [x for x in entries if str(x.get('CFBundleIdentifier', '')).endswith('IOStorageFamily')][0]
for key in sorted(target):
    value = target[key]
    if isinstance(value, (int, str)) and len(str(value)) < 48:
        print(f'  {key} = {value}')
