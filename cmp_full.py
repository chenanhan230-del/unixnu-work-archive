#!/usr/bin/env python3
"""Field-by-field comparison of the known-good boot image and ours."""
import gzip
import pathlib
import struct
import zlib

GOOD = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnu-usb.img')
OURS = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/Mu-paint-gz.img')


def dump(name, path):
    data = path.read_bytes()
    print(f'== {name}: {len(data)} bytes')
    fields = struct.unpack_from('<10I', data, 8)
    keys = ['kernel_size', 'kernel_addr', 'ramdisk_size', 'ramdisk_addr', 'second_size',
            'second_addr', 'tags_addr', 'page_size', 'header_version', 'os_version']
    page = fields[7]
    print('   header:', {k: hex(v) for k, v in zip(keys, fields)})
    print('   name:', data[48:64].rstrip(b'\0'))
    print('   cmdline:', data[64:64 + 512].split(b'\0')[0][:80])
    print('   id:', data[576:608].hex()[:32])
    print('   extra:', data[608:608 + 1024].split(b'\0')[0][:60])
    start = page
    kernel = data[start:start + fields[0]]
    ramdisk = data[start + ((fields[0] + page - 1) // page) * page:][:fields[2]]
    print('   ramdisk first bytes:', ramdisk[:16].hex(), 'size', len(ramdisk))
    unpacker = zlib.decompressobj(16 + zlib.MAX_WBITS)
    payload = unpacker.decompress(kernel)
    print('   gzip: decompressed', len(payload), 'eof', unpacker.eof, 'unused', len(unpacker.unused_data),
          'header flags', kernel[:10].hex())
    if payload:
        print('   payload head:', payload[:16].hex())
        print('   text_offset', hex(struct.unpack_from('<Q', payload, 8)[0]),
              'image_size', hex(struct.unpack_from('<Q', payload, 16)[0]),
              'magic', payload[56:60])
    tail = data[start + ((fields[0] + page - 1) // page) * page + ((fields[2] + page - 1) // page) * page:]
    print('   trailing bytes after ramdisk:', len(tail), tail[:16].hex())


dump('good', GOOD)
dump('ours', OURS)
