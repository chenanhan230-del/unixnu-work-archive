#!/usr/bin/env python3
"""Use the working image's own boot shim, with our firmware volume as the payload behind it."""
import gzip
import pathlib
import struct
import subprocess
import sys
import zlib

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
GOOD = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img')

data = GOOD.read_bytes()
page = struct.unpack_from('<I', data, 8 + 7 * 4)[0]
kernel_size = struct.unpack_from('<I', data, 8)[0]
kernel = data[page:page + kernel_size]
payload = zlib.decompressobj(16 + zlib.MAX_WBITS).decompress(kernel)

shim_end = payload.find(b'XNUP')
print('payload', len(payload), 'XNUP at', hex(shim_end) if shim_end >= 0 else 'not found')
shim = payload[:shim_end] if shim_end > 0 else payload[:1024]
(OUT / 'hakios-shim.bin').write_bytes(shim)
print('their shim', len(shim), 'first words', shim[:16].hex())

fd = (MU / 'Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
image = shim + fd
(OUT / 'kernel').write_bytes(gzip.compress(image, 9, mtime=0))
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'), '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'Mu-hkshim.img')], check=True)
print('Mu-hkshim.img', (OUT / 'Mu-hkshim.img').stat().st_size)
