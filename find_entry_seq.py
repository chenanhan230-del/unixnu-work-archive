#!/usr/bin/env python3
"""Look for the SCTLR/ISB/CPACR entry sequence in the kernel and report what is actually there."""
import pathlib
import struct

KERNEL = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho')
data = KERNEL.read_bytes()

ncmds = struct.unpack_from('<I', data, 16)[0]
offset = 32
symbols, segments = {}, []
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', data, offset)
    if cmd == 0x2:
        symoff, nsyms, stroff, strsize = struct.unpack_from('<IIII', data, offset + 8)
        strings = data[stroff:stroff + strsize]
        for index in range(nsyms):
            strx, n_type, n_sect, n_desc, n_value = struct.unpack_from('<IBBHQ', data, symoff + index * 16)
            if n_value:
                symbols[strings[strx:strings.find(b'\0', strx)].decode('utf-8', 'replace')] = n_value
    elif cmd == 0x19:
        name = data[offset + 8:offset + 24].split(b'\0')[0].decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', data, offset + 24)
        segments.append((vmaddr, vmsize, fileoff))
    offset += cmdsize


def file_offset(va):
    for vmaddr, vmsize, fileoff in segments:
        if vmaddr <= va < vmaddr + vmsize:
            return fileoff + (va - vmaddr)
    raise KeyError(hex(va))


start = symbols.get('_start_first_cpu')
print('_start_first_cpu', hex(start) if start else None)
if start:
    for delta in range(0, 0x8000, 4):
        at = file_offset(start + delta)
        word = struct.unpack_from('<I', data, at)[0]
        if word == 0xD5181000:  # msr sctlr_el1, x0
            window = [struct.unpack_from('<I', data, file_offset(start + delta + step))[0]
                      for step in (0, 4, 0x20, 0x24)]
            print(f'  candidate at +{delta:#x}:', [hex(w) for w in window])
