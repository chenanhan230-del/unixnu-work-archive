#!/usr/bin/env python3
import pathlib
import struct

path = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/boot/boot.img')
data = path.read_bytes()
fields = struct.unpack_from('<10I', data, 8)
names = ['kernel_size', 'kernel_addr', 'ramdisk_size', 'ramdisk_addr', 'second_size', 'second_addr',
         'tags_addr', 'page_size', 'header_version', 'os_version']
for name, value in zip(names, fields):
    print(f'{name:14s} {value:#x}' if name.endswith('addr') or name.endswith('size') and value > 0xfff else f'{name:14s} {value}')
print('cmdline', data[0x40:0x240].split(b'\0')[0][:80])
