#!/usr/bin/env python3
"""Fix verify()'s slice for header_version 0/1: the kernel starts after one header page."""
import io
import pathlib

PATH = pathlib.Path('/root/UniXNU/scripts/unixnu/bootimg.py')
OLD = """        start = 0
        ramdisk_start = page * (1 + -(-kernel_size // page))"""
NEW = """        start = page          # UNIXNU_VERIFY_PAGE: the kernel follows one header page in v0/v1
        ramdisk_start = page * (1 + -(-kernel_size // page))"""

source = io.open(PATH, encoding='utf-8').read()
if 'UNIXNU_VERIFY_PAGE' in source:
    print('already fixed')
elif OLD in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('verify(): kernel slice starts after the header page')
else:
    print('anchor missing')
