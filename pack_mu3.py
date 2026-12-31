#!/usr/bin/env python3
"""Repack the Mu-Silicium image with a corrected ARM64 header on the boot shim.

The shim's header carries FD_SIZE as the image size, but the image also contains the 112-byte header
itself, so a strict ABL rejects the boot image with "Load Error". Write the real length instead and try
text_offset 0 (the Android boot header decides where the kernel lands).
"""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
MODE = sys.argv[1] if len(sys.argv) > 1 else 'RELEASE'
TEXT_OFFSET = 0

fd = (MU / f'Build/redwoodPkg/{MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
dtb = (MU / 'Resources/DTBs/redwood.dtb').read_bytes()

shim = bytearray((OUT / 'BootShim.bin').read_bytes())
total = len(shim) + len(fd)
shim[8:16] = struct.pack('<Q', TEXT_OFFSET)
shim[16:24] = struct.pack('<Q', total)
assert shim[56:60] == b'ARM\x64', shim[56:60]

image = bytes(shim) + fd
(OUT / 'shim+fd.bin').write_bytes(image)
(OUT / 'Image.gz').write_bytes(gzip.compress(image, 9, mtime=0))

subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'),
                '--ramdisk', str(MU / 'Resources/ramdisk'),
                '--header_version', '1',
                '-o', str(OUT / 'Mu-redwood.img')], check=True)

print(f'shim {len(shim)} + fd {len(fd)} = {total:#x}; text_offset {TEXT_OFFSET:#x}')
