#!/usr/bin/env python3
"""Try the boot-image layouts one at a time: gzip only, raw plus dtb, raw only."""
import gzip
import pathlib
import struct
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
MODE = 'RELEASE'
variant = sys.argv[1]

fd = (MU / f'Build/redwoodPkg/{MODE}_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
dtb = (MU / 'Resources/DTBs/redwood.dtb').read_bytes()
shim = bytearray((OUT / 'BootShim.bin').read_bytes())
total = len(shim) + len(fd)
shim[8:16] = struct.pack('<Q', 0)
shim[16:24] = struct.pack('<Q', total)
image = bytes(shim) + fd
(OUT / 'shim+fd.bin').write_bytes(image)

if variant == 'gz':
    kernel = gzip.compress(image, 9, mtime=0)
elif variant == 'gz-dtb':
    kernel = gzip.compress(image, 9, mtime=0) + dtb
elif variant == 'raw-dtb':
    kernel = image + dtb
elif variant == 'raw':
    kernel = image
else:
    raise SystemExit('unknown variant')

(OUT / 'kernel').write_bytes(kernel)
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'),
                '--ramdisk', str(MU / 'Resources/ramdisk'),
                '--header_version', '1',
                '-o', str(OUT / f'Mu-{variant}.img')], check=True)
print(variant, len(kernel))
