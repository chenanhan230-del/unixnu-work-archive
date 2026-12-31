#!/usr/bin/env python3
"""Parse the __LINKINFO binary plist: it should be the prelinked kernel's kext symbol table."""
import plistlib
import sys
from pathlib import Path

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/kits/NativePrelink')
import native_prelink as np

data = Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
seg = next(s for s in image['segments'] if s['name'] == '__LINKINFO')
blob = data[seg['fileoff']:seg['fileoff'] + seg['size']]
trimmed = blob.rstrip(b'\x00')
print('blob', len(blob), 'trimmed', len(trimmed))
plist = None
for candidate in (trimmed, blob):
    try:
        plist = plistlib.loads(candidate)
        break
    except Exception as exc:
        print('parse attempt failed:', exc)
if plist is None:
    raise SystemExit('cannot parse __LINKINFO')
print('top-level keys:', list(plist)[:6])
for key, value in plist.items():
    print(f'  {key}: {type(value).__name__}', (len(value) if hasattr(value, "__len__") else value))
sets = plist.get('SymbolsSets') or []
if sets:
    entry = sets[0]
    print('first set keys:', list(entry)[:6] if isinstance(entry, dict) else type(entry))
    print('   sample:', str(entry)[:220])
weak = plist.get('WeakRefFallbackSymbols')
if weak:
    items = list(weak.items())[:5] if isinstance(weak, dict) else weak[:5]
    print('weak refs sample:', items)
