#!/usr/bin/env python3
"""Test whether ABL cares about the gzip expansion ratio: same image at -0, -1 and -9."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')

fd = (MU / 'Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
shim = bytearray((OUT / 'shim-paint.bin').read_bytes())
shim[8:16] = struct.pack('<Q', 0xFFFFFFFF80000000)
shim[16:24] = struct.pack('<Q', len(shim) + len(fd))
image = bytes(shim) + fd

for level in (0, 1, 9):
    kernel = gzip.compress(image, level, mtime=0)
    (OUT / 'kernel').write_bytes(kernel)
    out = OUT / f'Mu-lvl{level}.img'
    subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                    '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                    '--header_version', '1', '-o', str(out)], check=True)
    print(f'level {level}: compressed {len(kernel)} decompressed {len(image)} image {out.stat().st_size}')
