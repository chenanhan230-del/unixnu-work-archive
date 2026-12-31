#!/usr/bin/env python3
"""Decompress the known-good image's kernel and print its ARM64 header the way ABL sees it."""
import pathlib
import struct
import zlib

data = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img').read_bytes()
kernel_size, kernel_addr, ramdisk_size, ramdisk_addr, second, second_addr, tags, page, _, _ = \
    struct.unpack_from('<10I', data, 8)
kernel = data[page:page + kernel_size]
unpacker = zlib.decompressobj(16 + zlib.MAX_WBITS)
payload = unpacker.decompress(kernel)
print('compressed', kernel_size, '-> decompressed', len(payload), 'eof', unpacker.eof,
      'unused', len(unpacker.unused_data))
text_offset, image_size = struct.unpack_from('<QQ', payload, 8)
print(f'text_offset {text_offset:#x}  image_size {image_size:#x}  (decompressed {len(payload):#x})')
print('magic', payload[56:60], 'first words', payload[:8].hex())
