#!/usr/bin/env python3
"""Pack the firmware volume the way the known-good image does: gzip'd kernel, text_offset 0xffffffff80000000."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
MODE = 'RELEASE'
TEXT_OFFSET = 0xFFFFFFFF80000000

fd = (MU / f'Build/redwoodPkg/{MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
shim = bytearray((OUT / 'shim-paint.bin').read_bytes())
total = len(shim) + len(fd)
shim[8:16] = struct.pack('<Q', TEXT_OFFSET)
shim[16:24] = struct.pack('<Q', total)
assert shim[56:60] == b'ARM\x64'

image = bytes(shim) + fd
(OUT / 'shim+fd.bin').write_bytes(image)
kernel = gzip.compress(image, 9, mtime=0)
(OUT / 'kernel').write_bytes(kernel)

subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'),
                '--ramdisk', str(MU / 'Resources/ramdisk'),
                '--header_version', '1',
                '-o', str(OUT / 'Mu-paint-gz.img')], check=True)
print(f'text_offset {TEXT_OFFSET:#x} image_size {total:#x} gz {len(kernel)}')
