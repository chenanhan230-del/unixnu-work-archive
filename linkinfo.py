#!/usr/bin/env python3
"""What is in __LINKINFO? It should be the kext symbol table of a prelinked kernel."""
import struct
import sys
from pathlib import Path

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/kits/NativePrelink')
import native_prelink as np

data = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
seg = next(s for s in image['segments'] if s['name'] == '__LINKINFO')
blob = data[seg['fileoff']:seg['fileoff'] + seg['size']]
print(f"__LINKINFO va={seg['va']:#x} size={seg['size']:#x}")
print('head:', blob[:64].hex())
first = struct.unpack_from('<IIII', blob, 0)
print('first four u32:', [hex(x) for x in first])
for offset in (0, 8, 16, 32):
    print(f'  at {offset:#x}:', blob[offset:offset + 32].hex())
# look for readable strings
strings = [b for b in blob.split(b'\0') if len(b) > 6 and all(32 <= c < 127 for c in b)]
print('string samples:', [s.decode() for s in strings[:8]])
