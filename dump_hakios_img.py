#!/usr/bin/env python3
import pathlib
import struct

for path in ('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img',):
    data = pathlib.Path(path).read_bytes()
    print('==', path, len(data), 'bytes, magic', data[:8])
    version = struct.unpack_from('<I', data, 40)[0]
    print('header_version', version)
    fields = struct.unpack_from('<10I', data, 8)
    names = ['kernel_size', 'kernel_addr', 'ramdisk_size', 'ramdisk_addr', 'second_size', 'second_addr',
             'tags_addr', 'page_size', 'header_version2', 'os_version']
    for name, value in zip(names, fields):
        print(f'  {name:15s} {value:#x}')
    page = fields[7] or 2048
    print('  kernel head', data[page:page + 4].hex())
