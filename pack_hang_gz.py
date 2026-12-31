#!/usr/bin/env python3
"""gzip'd hang shim: a loadable image whose payload spins forever, to prove the shim really executes."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')

shim = bytearray((OUT / 'shim-hang.bin').read_bytes())
shim[8:16] = struct.pack('<Q', 0xFFFFFFFF80000000)
shim[16:24] = struct.pack('<Q', 0x2B1EA0)
image = bytes(shim) + bytes(0x100000)
(OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'Mu-hang-gz.img')], check=True)
print('Mu-hang-gz.img', (OUT / 'Mu-hang-gz.img').stat().st_size)
