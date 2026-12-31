#!/bin/bash
/root/bin/python3 - <<'PY'
import struct, collections
p = '/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed'
data = open(p,'rb').read()
magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags, res = struct.unpack_from('<IiiIIIII', data, 0)
print(f'magic={magic:#x} cputype={cputype} filetype={filetype} ncmds={ncmds} sizeofcmds={sizeofcmds}')
off = 32
counts = collections.Counter()
first = {}
for _ in range(ncmds):
    cmd, cmdsize = struct.unpack_from('<II', data, off)
    counts[cmd] += 1
    first.setdefault(cmd, off)
    off += cmdsize
for cmd, n in counts.most_common(12):
    print(f'  cmd {cmd:#x} ({cmd}) x{n} first@{first[cmd]:#x}')
PY
