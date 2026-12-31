#!/usr/bin/env python3
"""Make xl include a device tree entry in the run payload when XL_DTB is set."""
import io
import pathlib

PATH = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xl')
source = io.open(PATH, encoding='utf-8').read()

OLD = 'mkpayload.py -o run-payload.bin kernel=$K ${rd:+ramdisk=$rd} --cmdline'
NEW = 'mkpayload.py -o run-payload.bin kernel=$K ${rd:+ramdisk=$rd} ${XL_DTB:+dtb=$XL_DTB} --cmdline'

if '${XL_DTB:+dtb=$XL_DTB}' in source:
    print('already patched')
elif OLD in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('xl: XL_DTB now ships a device tree with the payload')
else:
    print('anchor missing')
