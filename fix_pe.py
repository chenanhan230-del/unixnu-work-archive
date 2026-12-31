#!/usr/bin/env python3
"""Clear IMAGE_FILE_DLL from UniXNU.efi's PE header so U-Boot's bootefi accepts it as an application."""
import pathlib
import struct

SRC = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/UniXNU.efi')
DST = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/05-fw/UniXNU-app.efi')

data = bytearray(SRC.read_bytes())
pe = struct.unpack_from('<I', data, 0x3c)[0]
chars_offset = pe + 4 + 18
chars = struct.unpack_from('<H', data, chars_offset)[0]
print(f'characteristics {chars:#06x} -> {chars & ~0x2000:#06x}')
struct.pack_into('<H', data, chars_offset, chars & ~0x2000)
DST.write_bytes(data)
print('wrote', DST, len(data))
