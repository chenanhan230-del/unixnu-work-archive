#!/usr/bin/env python3
"""Locate IOBlockStorageDevice metadata in the kernelcache and show which segment holds it."""
import sys
from pathlib import Path

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/kits/NativePrelink')
import native_prelink as np

data = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
segments = image['segments']


def va_of(offset):
    for seg in segments:
        if seg['fileoff'] <= offset < seg['fileoff'] + seg['filesize']:
            return seg['name'], seg['va'] + (offset - seg['fileoff'])
    return '?', 0


needle = b'IOBlockStorageDevice'
hits = []
start = 0
while True:
    at = data.find(needle, start)
    if at < 0 or len(hits) > 12:
        break
    seg, va = va_of(at)
    hits.append((seg, hex(va), data[max(0, at - 24):at + 40]))
    start = at + 1
for seg, va, ctx in hits:
    printable = ''.join(chr(c) if 32 <= c < 127 else '.' for c in ctx)
    print(f'{seg:16s} {va:>18s}  {printable}')
