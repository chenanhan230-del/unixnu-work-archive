#!/usr/bin/env python3
"""Where does the abstract block vtable live? Scan the kernelcache for 16 zero bytes followed by the
inherited method pointers that build-native-storage-bindings.py looks for."""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/scripts')
import numpy_macho as npk  # noqa: E402

KC = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed')
LAYOUT = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/bindings/kernel.json')

kernel = KC.read_bytes()
image = npk.macho(kernel)
layout = json.loads(LAYOUT.read_text())
extents = [e for e in layout['extents'] if e['module'] == 'com.apple.iokit.IOStorageFamily']
print('extents:', [(e['segment'], hex(e['va']), hex(e['size'])) for e in extents])
exports = npk.exports(kernel, image)
print('exported symbols:', sum(len(v) for v in exports.values()))
for ext in extents:
    if ext['segment'] != '__DATA_CONST':
        continue
    try:
        offset = npk.backed_offset(image['segments'], ext['va'], ext['size'], len(kernel))
    except Exception as exc:                                   # noqa: BLE001
        print('cannot map', ext['segment'], exc)
        continue
    blob = kernel[offset:offset + ext['size']]
    zeros = blob.count(b'\x00' * 16)
    print(f'__DATA_CONST file offset {offset:#x}, {len(blob)} bytes, zero16 runs: {zeros}')
    hits = 0
    for at in range(0, len(blob) - 16, 8):
        if blob[at:at + 16] != bytes(16):
            continue
        first = struct.unpack_from('<Q', blob, at + 16)[0] if at + 24 <= len(blob) else 0
        if first >= 0xfffffff000000000:
            hits += 1
            names = exports.get(first, [])
            if hits <= 5:
                print(f'  candidate at {hex(ext["va"] + at)} first={hex(first)} names={names[:2]}')
    print('  plausible vtable starts:', hits)