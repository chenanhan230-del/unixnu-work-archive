#!/usr/bin/env python3
"""Pack with the same image_size field the working image uses (0x2B1EA0), which is larger than the payload."""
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
shim[16:24] = struct.pack('<Q', 0x2B1EA0)
image = bytes(shim) + fd
(OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'Mu-imgsz.img')], check=True)
print('payload', len(image), 'image_size field 0x2b1ea0', (OUT / 'Mu-imgsz.img').stat().st_size)
