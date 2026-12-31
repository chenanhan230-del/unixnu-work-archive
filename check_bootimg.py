#!/usr/bin/env python3
import pathlib
import struct

path = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/boot/boot.img')
data = path.read_bytes()
print('size', len(data))
print('magic', data[:8])
version = struct.unpack_from('<I', data, 40)[0]
print('header_version', version)
if version >= 3:
    kernel_size, ramdisk_size, _os, header_size = struct.unpack_from('<4I', data, 8)
    page = 4096
    start = page * max(1, -(-header_size // page))
else:
    kernel_size, kernel_addr, ramdisk_size, _, second, _, tags, page, _, _ = struct.unpack_from('<10I', data, 8)
    start = page
print('pagesize', page, 'kernel_size', kernel_size, 'start', start, 'ramdisk_size', ramdisk_size)
print('kernel head', data[start:start + 4].hex())
print('kernel is gzip:', data[start:start + 2] == b'\x1f\x8b')
