#!/usr/bin/env python3
"""Resolve the new panic addresses and find the full 'Missing mandatory property' string."""
import pathlib
import re
import struct
import sys

KERNEL = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho')
TARGETS = [int(v, 16) for v in sys.argv[1:]] or [0xfffffff007434038, 0xfffffff00742b030, 0xfffffff00743d190]

data = KERNEL.read_bytes()
ncmds = struct.unpack_from('<I', data, 16)[0]
offset = 32
symbols, segments = [], []
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', data, offset)
    if cmd == 0x2:
        symoff, nsyms, stroff, strsize = struct.unpack_from('<IIII', data, offset + 8)
        strings = data[stroff:stroff + strsize]
        for index in range(nsyms):
            strx, n_type, n_sect, n_desc, n_value = struct.unpack_from('<IBBHQ', data, symoff + index * 16)
            if n_value:
                name = strings[strx:strings.find(b'\0', strx)].decode('utf-8', 'replace')
                symbols.append((n_value, name))
    elif cmd == 0x19:
        name = data[offset + 8:offset + 24].split(b'\0')[0].decode('utf-8', 'replace')
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', data, offset + 24)
        segments.append((vmaddr, vmsize, fileoff, filesize, name))
    offset += cmdsize

symbols.sort()
for target in TARGETS:
    below = [entry for entry in symbols if entry[0] <= target]
    if below:
        address, name = below[-1]
        print(f'{target:#x} -> {name} + {target - address:#x}')
    else:
        print(f'{target:#x} -> no symbol')

print('--- strings mentioning the message ---')
for vmaddr, vmsize, fileoff, filesize, name in segments:
    blob = data[fileoff:fileoff + filesize]
    for match in re.finditer(rb'Missing mandatory property[^\0]{0,80}', blob):
        print(f'[{name}] {match.group(0).decode("utf-8", "replace")}')
