#!/usr/bin/env python3
"""Compare the ARM64 header of the known-good HakiOS image with ours, and report the exact differences."""
import gzip
import pathlib
import struct

HAKIOS = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img')
OURS = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/Mu-paint.img')


def header_of(path):
    data = path.read_bytes()
    version = struct.unpack_from('<I', data, 40)[0]
    if version >= 3:
        kernel_size, ramdisk_size, _os, header_size = struct.unpack_from('<4I', data, 8)
        page = 4096
        start = page * max(1, -(-header_size // page))
    else:
        kernel_size, kernel_addr, ramdisk_size, ramdisk_addr, second, second_addr, tags, page, _, _ = \
            struct.unpack_from('<10I', data, 8)
        start = page
    kernel = data[start:start + kernel_size]
    info = {'version': version, 'page': page, 'kernel_size': kernel_size,
            'kernel_addr': kernel_addr, 'ramdisk_addr': ramdisk_addr, 'tags': tags}
    try:
        payload = gzip.decompress(kernel)
        info['compression'] = 'gzip'
    except Exception:
        payload = kernel
        info['compression'] = 'raw'
    info['payload_len'] = len(payload)
    if len(payload) >= 64:
        text_offset, image_size = struct.unpack_from('<QQ', payload, 8)
        info['text_offset'] = text_offset
        info['image_size'] = image_size
        info['magic'] = payload[56:60]
        info['words'] = payload[:8].hex()
    return info


for name, path in (('hakios', HAKIOS), ('ours', OURS)):
    try:
        print(name, header_of(path))
    except FileNotFoundError:
        print(name, 'missing')
