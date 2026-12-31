#!/usr/bin/env python3
"""Walk the firmware volume to see what its first executable module is (SEC/PEI core vs DXE only)."""
import pathlib
import struct

fd = pathlib.Path('/root/uefi-work/Mu-Silicium/Build/redwoodPkg/RELEASE_CLANGPDB/FV/SILICIUM_UEFI.fd').read_bytes()
sig = fd[0x28:0x2c]
print('FV signature', sig, 'size', hex(len(fd)))
fv_len = struct.unpack_from('<Q', fd, 0x20)[0]
print('FV length field', hex(fv_len), 'header length', hex(struct.unpack_from('<H', fd, 0x30)[0]))

header_len, ext_len = struct.unpack_from('<HH', fd, 0x30)
offset = (header_len + ext_len + 7) & ~7
count = 0
while offset + 24 <= len(fd) and count < 12:
    name = fd[offset:offset + 16]
    if name == b'\xff' * 16:
        break
    integrity, ftype, attr = struct.unpack_from('<HB B', fd, offset + 16)
    size = (integrity >> 8) * 12 if False else None
    file_size = int.from_bytes(fd[offset + 20:offset + 23], 'little')
    type_names = {0x01: 'RAW', 0x02: 'FREEFORM', 0x03: 'SEC', 0x04: 'PEI', 0x05: 'DXE',
                  0x06: 'PAD', 0x07: 'FV', 0x08: 'COMPRESS', 0x09: 'GUID'}
    print(f'file {count}: type {ftype} ({type_names.get(ftype, "?")}) size {file_size} name {name.rstrip(chr(0).encode())[:12]}')
    if file_size <= 0:
        break
    offset = (offset + file_size + 7) & ~7
    count += 1
