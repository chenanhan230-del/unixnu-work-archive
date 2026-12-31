#!/usr/bin/env python3
"""Pack our U-Boot the way the known-good image is packed: gzip of the binary, plus a ramdisk."""
import gzip
import pathlib
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
UBOOT = pathlib.Path('/root/uefi-work/u-boot/u-boot.bin')

kernel = gzip.compress(UBOOT.read_bytes(), 9, mtime=0)
(OUT / 'kernel').write_bytes(kernel)
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'),
                '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'uboot-fastboot.img')], check=True)
print('uboot-fastboot.img', (OUT / 'uboot-fastboot.img').stat().st_size)
