#!/usr/bin/env python3
"""Where do the exported symbol addresses live, and which data segment holds tables of them?"""
import json
import struct
import sys
from pathlib import Path

TREE = Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
sys.path.insert(0, str(TREE / 'kits/NativePrelink'))
import native_prelink as np                                    # noqa: E402

data = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
segments = {s['name']: s for s in image['segments']}
exports = np.exports(data, image)

buckets = {}
for address in exports:
    for name, seg in segments.items():
        if seg['va'] <= address < seg['va'] + seg['size']:
            buckets[name] = buckets.get(name, 0) + 1
            break
print('exported addresses per segment:', buckets)

own = [e for e in json.loads(Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/bindings/kernel.json').read_text())['extents']
       if e['module'] == 'com.apple.iokit.IOStorageFamily']
low = min(e['va'] for e in own if e['segment'] in ('__TEXT', '__TEXT_EXEC'))
high = max(e['va'] + e['size'] for e in own if e['segment'] in ('__TEXT', '__TEXT_EXEC'))
names = [name for address, names in exports.items() if low <= address < high for name in names]
print(f'exported symbols inside IOStorageFamily text ({low:#x}): {len(names)}')
print('  sample:', names[:5])

for segname in ('__PRELINK_DATA', '__PLK_DATA_CONST', '__DATA_CONST', '__DATA'):
    seg = segments.get(segname)
    if not seg:
        continue
    blob = data[seg['fileoff']:seg['fileoff'] + seg['size']]
    hits = 0
    for at in range(0, len(blob) - 16 * 8, 8):
        if blob[at:at + 16] != bytes(16):
            continue
        pointers = struct.unpack_from('<8Q', blob, at + 16)
        if all(p in exports for p in pointers):
            hits += 1
    print(f'{segname}: {hits} zero16 tables whose 8 slots are all exported symbols')
