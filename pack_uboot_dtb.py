#!/usr/bin/env python3
"""Pack our U-Boot with the device tree appended, as the working image does."""
import gzip
import pathlib
import subprocess
import sys

MU = pathlib.Path('/root/uefi-work/Mu-Silicium')
OUT = pathlib.Path('/root/uefi-work/redwood-boot')
UBOOT = pathlib.Path('/root/uefi-work/u-boot/u-boot.bin')
DTB = MU / 'Resources/DTBs/redwood.dtb'

kernel = gzip.compress(UBOOT.read_bytes(), 9, mtime=0) + DTB.read_bytes()
(OUT / 'kernel').write_bytes(kernel)
subprocess.run([sys.executable, str(MU / 'Resources/Scripts/mkbootimg.py'),
                '--kernel', str(OUT / 'kernel'),
                '--ramdisk', str(OUT / 'ramdisk-real'),
                '--header_version', '1', '-o', str(OUT / 'uboot-fastboot-dtb.img')], check=True)
print('image', (OUT / 'uboot-fastboot-dtb.img').stat().st_size)
