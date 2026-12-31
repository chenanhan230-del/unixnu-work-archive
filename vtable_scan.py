#!/usr/bin/env python3
"""Find the IOBlockStorageDevice abstract vtable by scanning the whole __PLK_DATA_CONST for a
zero16 + pointer-table whose entries all land inside IOStorageFamily's own text."""
import json
import struct
import sys
from pathlib import Path

TREE = Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
sys.path.insert(0, str(TREE / 'kits/NativePrelink'))
import native_prelink as np                                    # noqa: E402

KC = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed')
LAYOUT = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/bindings/kernel.json')

data = KC.read_bytes()
image = np.macho(data)
segments = {s['name']: s for s in image['segments']}
for name in ('__PLK_DATA_CONST', '__PRELINK_TEXT', '__PLK_TEXT_EXEC'):
    s = segments.get(name)
    if s:
        print(f'{name}: va={s["va"]:#x} size={s["size"]:#x} fileoff={s["fileoff"]:#x}')

layout = json.loads(LAYOUT.read_text())
own = [e for e in layout['extents'] if e['module'] == 'com.apple.iokit.IOStorageFamily'
       and e['segment'] in ('__TEXT_EXEC', '__TEXT')]
low = min(e['va'] for e in own)
high = max(e['va'] + e['size'] for e in own)
print(f'IOStorageFamily text: {low:#x}..{high:#x}')

target = segments['__PLK_DATA_CONST']
offset = target['fileoff']
blob = data[offset:offset + target['size']]
print(f'__PLK_DATA_CONST at file {offset:#x}, {len(blob)} bytes')

found = []
for at in range(0, len(blob) - 16 * 8, 8):
    if blob[at:at + 16] != bytes(16):
        continue
    pointers = struct.unpack_from('<8Q', blob, at + 16)
    if all(low <= p < high for p in pointers):
        found.append((target['va'] + at, pointers))
print(f'candidates whose first 8 slots all point into IOStorageFamily text: {len(found)}')
for va, pointers in found[:4]:
    print(f'  vtable {va:#x}: {[hex(p) for p in pointers]}')
