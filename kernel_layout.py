#!/usr/bin/env python3
"""Report the segment layout of the freshly linked kernel the way XNULOADER sees it."""
import pathlib
import struct

path = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/kernel/kernel.macho')
data = path.read_bytes()
magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags, _ = struct.unpack_from('<IiiIIIII', data, 0)
print(f'magic {magic:#x} size {len(data)}')
lo, hi = None, None
offset = 32
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', data, offset)
    if cmd == 0x19:
        name = data[offset + 8:offset + 24].split(b'\0')[0].decode('utf-8', 'replace')
        vmaddr, vmsize = struct.unpack_from('<QQ', data, offset + 24)
        if vmsize:
            print(f'  {name:18s} {vmaddr:#x} + {vmsize:#x}')
            lo = vmaddr if lo is None else min(lo, vmaddr)
            hi = vmaddr + vmsize if hi is None else max(hi, vmaddr + vmsize)
    offset += cmdsize
print(f'vm_lo {lo:#x}  vm_hi {hi:#x}  (XNULOADER wants vm_lo >= 0xfffffff007004000)')
