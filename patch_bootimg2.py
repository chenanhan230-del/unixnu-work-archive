#!/usr/bin/env python3
"""Rewrite the shim's ARM64 header: text_offset 0 (the boot header decides the load address),
image_size = shim + firmware volume."""
import io
import pathlib

PATH = pathlib.Path('/root/UniXNU/scripts/unixnu/bootimg.py')
MARKER = 'UNIXNU_PATCH_IMAGE_SIZE'
OLD_BLOCK = """    if requires_header:
        # UNIXNU_PATCH_IMAGE_SIZE: BootShim.S writes the firmware volume size; the loader needs the size of
        # the whole image (shim plus volume), so rewrite the field before packing.
        shim = shim[:16] + struct.pack('<Q', len(shim) + size) + shim[24:]
        if shim[56:60] != b'ARM\\x64' or struct.unpack_from('<QQ', shim, 8) != (base, len(shim) + size):
            raise Error('the ARM64 image header does not describe the shim plus the firmware volume')"""

NEW_BLOCK = """    if requires_header:
        # UNIXNU_PATCH_IMAGE_SIZE: BootShim.S writes FD_BASE as the text offset and the volume size as the
        # image size. The Android boot header already decides where the kernel is loaded, so the ARM64
        # header wants a relative offset of zero and the size of the whole image.
        shim = shim[:8] + struct.pack('<QQ', 0, len(shim) + size) + shim[24:]
        if shim[56:60] != b'ARM\\x64' or struct.unpack_from('<Q', shim, 16)[0] != len(shim) + size:
            raise Error('the ARM64 image header does not describe the shim plus the firmware volume')"""

source = io.open(PATH, encoding='utf-8').read()
if 'UNIXNU_PATCH_IMAGE_SIZE: BootShim.S writes FD_BASE' in source:
    print('already patched to the relative header')
elif OLD_BLOCK in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD_BLOCK, NEW_BLOCK, 1))
    print('bootimg.py: ARM64 header now relative (text_offset 0)')
else:
    print('anchor missing; nothing changed')
