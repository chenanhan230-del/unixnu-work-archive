#!/usr/bin/env python3
"""Looser scan: tables in __PLK_DATA_CONST with at least two pointers into IOStorageFamily's text."""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/kits/NativePrelink')
import native_prelink as np

data = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
seg = next(s for s in image['segments'] if s['name'] == '__PLK_DATA_CONST')
blob = data[seg['fileoff']:seg['fileoff'] + seg['size']]
low, high = 0xfffffff005283580, 0xfffffff005285550

found = []
for at in range(0, len(blob) - 16 * 8, 8):
    if blob[at:at + 16] != bytes(16):
        continue
    pointers = struct.unpack_from('<12Q', blob, at + 16)
    inside = sum(1 for p in pointers if low <= p < high)
    if inside >= 2:
        found.append((seg['va'] + at, inside, pointers))
print(f'tables with >=2 pointers into IOStorageFamily text: {len(found)}')
for va, inside, pointers in found[:6]:
    print(f'  {va:#x} inside={inside} {[hex(p) for p in pointers[:6]]}')
