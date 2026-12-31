#!/usr/bin/env python3
"""Same header and ramdisk as the good image; vary only the decompressed payload size."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
shim_base = bytearray((OUT / 'shim-paint.bin').read_bytes())

for size in (0x170000, 0x180000, 0x1A0000):
    total = len(shim_base) + size
    shim = bytearray(shim_base)
    shim[8:16] = struct.pack('<Q', 0xFFFFFFFF80000000)
    shim[16:24] = struct.pack('<Q', total)
    image = bytes(shim) + bytes(size)
    (OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
    out = OUT / f'Mu-sz-{size:x}.img'
    subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                    '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                    '--header_version', '1', '-o', str(out)], check=True)
    print(f'{size:#x}: decompressed {total:#x} image {out.stat().st_size}')
