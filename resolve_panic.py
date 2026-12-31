#!/usr/bin/env python3
"""Resolve kernel virtual addresses to the nearest preceding symbols in the linked kernel."""
import pathlib
import struct
import sys

KERNEL = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho')
TARGETS = [int(value, 16) for value in sys.argv[1:]] or [0xfffffff00742c650, 0xfffffff007a22870]

data = KERNEL.read_bytes()
ncmds = struct.unpack_from('<I', data, 16)[0]
offset = 32
symbols = []
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', data, offset)
    if cmd == 0x2:  # LC_SYMTAB
        symoff, nsyms, stroff, strsize = struct.unpack_from('<IIII', data, offset + 8)
        strings = data[stroff:stroff + strsize]
        for index in range(nsyms):
            strx, n_type, n_sect, n_desc, n_value = struct.unpack_from('<IBBHQ', data, symoff + index * 16)
            if n_value == 0:
                continue
            name = strings[strx:strings.find(b'\0', strx)].decode('utf-8', 'replace')
            symbols.append((n_value, name))
    offset += cmdsize

symbols.sort()
for target in TARGETS:
    below = [entry for entry in symbols if entry[0] <= target]
    if not below:
        print(f'{target:#x}: no symbol below')
        continue
    address, name = below[-1]
    print(f'{target:#x} -> {name} + {target - address:#x}   (symbol at {address:#x})')
