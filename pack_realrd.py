#!/usr/bin/env python3
"""Pack our firmware image with a real ramdisk instead of Mu-Silicium's five-byte 'dummy' file."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
GOOD = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img')
SIZE = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x1FF000

fd = (MU / 'Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
shim = bytearray((OUT / 'shim-paint.bin').read_bytes())
shim[8:16] = struct.pack('<Q', 0xFFFFFFFF80000000)
shim[16:24] = struct.pack('<Q', len(shim) + len(fd))
image = bytes(shim) + fd

# the good image's ramdisk: 151552 bytes after its kernel
data = GOOD.read_bytes()
page = struct.unpack_from('<I', data, 8 + 7 * 4)[0]
kernel_size, _, ramdisk_size = struct.unpack_from('<3I', data, 8)
ramdisk_start = page * (1 + (kernel_size + page - 1) // page)
ramdisk = data[ramdisk_start:ramdisk_start + ramdisk_size]
(OUT / 'ramdisk-real').write_bytes(ramdisk)
print('ramdisk', len(ramdisk), ramdisk[:8].hex())

(OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'Mu-real-rd.img')], check=True)
print('image', (OUT / 'Mu-real-rd.img').stat().st_size)
