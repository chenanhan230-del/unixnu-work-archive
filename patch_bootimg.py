#!/usr/bin/env python3
"""Rewrite the shim's ARM64 header image_size to cover shim + firmware volume."""
import io
import pathlib

PATH = pathlib.Path('/root/UniXNU/scripts/unixnu/bootimg.py')
OLD = """    if requires_header and (shim[56:60] != b'ARM\\x64' or struct.unpack_from('<QQ', shim, 8) != (base, len(shim) + size)):
        raise Error('the ARM64 image header does not describe the shim plus the firmware volume')"""
NEW = """    if requires_header:
        # UNIXNU_PATCH_IMAGE_SIZE: BootShim.S writes the firmware volume size; the loader needs the size of
        # the whole image (shim plus volume), so rewrite the field before packing.
        shim = shim[:16] + struct.pack('<Q', len(shim) + size) + shim[24:]
        if shim[56:60] != b'ARM\\x64' or struct.unpack_from('<QQ', shim, 8) != (base, len(shim) + size):
            raise Error('the ARM64 image header does not describe the shim plus the firmware volume')"""

source = io.open(PATH, encoding='utf-8').read()
if 'UNIXNU_PATCH_IMAGE_SIZE' in source:
    print('already patched')
else:
    if OLD not in source:
        raise SystemExit('anchor missing')
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('bootimg.py: image_size rewritten to shim + volume')
