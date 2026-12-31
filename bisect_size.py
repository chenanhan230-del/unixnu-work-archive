#!/usr/bin/env python3
"""Bisect the 'Load Error': pack the paint shim with a tiny payload, then with growing payloads."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
shim = bytearray((OUT / 'shim-paint.bin').read_bytes())

for size in (0x10000, 0x80000, 0x180000, 0x1FF000):
    payload = bytes(size)
    shim[8:16] = struct.pack('<Q', 0xFFFFFFFF80000000)
    shim[16:24] = struct.pack('<Q', len(shim) + len(payload))
    image = bytes(shim) + payload
    (OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
    out = OUT / f'Mu-size-{size:x}.img'
    subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                    '--kernel', str(OUT / 'kernel'), '--ramdisk', str(MU / 'Resources/ramdisk'),
                    '--header_version', '1', '-o', str(out)], check=True)
    print(size, out.name, out.stat().st_size)
