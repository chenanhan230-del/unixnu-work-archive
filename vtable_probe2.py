#!/usr/bin/env python3
import json
import struct
import sys
from pathlib import Path

TREE = Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
sys.path.insert(0, str(TREE / 'kits/NativePrelink'))
import native_prelink as np                                   # noqa: E402

KC = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed')
LAYOUT = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/bindings/kernel.json')

data = KC.read_bytes()
image = np.macho(data)
layout = json.loads(LAYOUT.read_text())
extents = [e for e in layout['extents'] if e['module'] == 'com.apple.iokit.IOStorageFamily']
print('extents:', [(e['segment'], hex(e['va']), hex(e['size'])) for e in extents])

exports = np.exports(data, image)
print('exported addresses:', len(exports))
text_low, text_high = 0xfffffff005283580, 0xfffffff005283580 + 0x1fd0
print('text range:', hex(text_low), hex(text_high))

for ext in extents:
    if ext['segment'] not in ('__DATA_CONST', '__DATA', '__PRELINK_DATA'):
        continue
    try:
        offset = np.backed_offset(image['segments'], ext['va'], ext['size'], len(data))
    except Exception as exc:                                   # noqa: BLE001
        print(f"  {ext['segment']}: cannot map ({exc})")
        continue
    blob = data[offset:offset + ext['size']]
    starts = 0
    hits = []
    for at in range(0, max(0, len(blob) - 24), 8):
        if blob[at:at + 16] != bytes(16):
            continue
        starts += 1
        pointees = struct.unpack_from('<QQQQ', blob, at + 16) if at + 48 <= len(blob) else (0, 0, 0, 0)
        in_text = sum(1 for p in pointees if text_low <= p < text_high)
        if len(hits) < 4:
            hits.append((hex(ext['va'] + at), in_text, [hex(p) for p in pointees[:2]],
                         [exports.get(p, [])[:1] for p in pointees[:2]]))
    print(f"  {ext['segment']}: {starts} zero16 starts")
    for h in hits:
        print('     ', h)
