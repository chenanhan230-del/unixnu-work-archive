#!/usr/bin/env python3
"""Compare the PE headers of UniXNU.efi and the loader.efi that U-Boot does boot."""
import pathlib
import struct

FILES = {
    'UniXNU.efi': '/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/UniXNU.efi',
    'loader.efi': '/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnuloader/loader.efi',
}

for name, path in FILES.items():
    data = pathlib.Path(path).read_bytes()
    print(f'== {name}: {len(data)} bytes, magic {data[:2]}')
    if data[:2] != b'MZ':
        print('   not a PE')
        continue
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    print(f'   PE offset {pe:#x}, signature {data[pe:pe+4]}')
    machine, nsections, timestamp, _, _, opt_size, chars = struct.unpack_from('<HHIIIHH', data, pe + 4)
    magic = struct.unpack_from('<H', data, pe + 24)[0]
    subsystem = struct.unpack_from('<H', data, pe + 24 + 68)[0]
    entry = struct.unpack_from('<I', data, pe + 24 + 16)[0]
    image_base = struct.unpack_from('<Q', data, pe + 24 + 24)[0]
    print(f'   machine {machine:#x} sections {nsections} opt {opt_size} chars {chars:#x}')
    print(f'   magic {magic:#x} subsystem {subsystem} entry {entry:#x} image_base {image_base:#x}')
