#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
if 'kext_header_segments' in s:
    print('already patched'); raise SystemExit(0)
old = """    entries = plist.get('_PrelinkInfoDictionary') or []"""
new = """    prelink = {name: (vmaddr, vmsize, fileoff, filesize) for name, vmaddr, vmsize, fileoff, filesize in segments(data)}
    text_base = prelink.get('__PRELINK_TEXT')

    def kext_header_segments(exec_addr):
        \"\"\"Each kext image sits at its load address inside __PRELINK_TEXT; its own LC_SEGMENT_64
        commands carry the final segment addresses.\"\"\"
        if not text_base or exec_addr is None:
            return []
        vmaddr, _vmsize, fileoff, _filesize = text_base
        at = fileoff + (int(exec_addr) - vmaddr)
        if at < 0 or at + 32 > len(data):
            return []
        if struct.unpack_from('<I', data, at)[0] != 0xFEEDFACF:
            return []
        found = []
        ncmds = struct.unpack_from('<I', data, at + 16)[0]
        offset = at + 32
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from('<II', data, offset)
            if cmd == LC_SEGMENT_64:
                name = data[offset + 8:offset + 24].split(b'\\0')[0].decode('utf-8', 'replace')
                seg_va, seg_size = struct.unpack_from('<QQ', data, offset + 24)
                if seg_va >= 0xfffffff000000000 and seg_size:
                    found.append((name, seg_va, seg_size))
            offset += cmdsize
        return found

    entries = plist.get('_PrelinkInfoDictionary') or []"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: read per-kext segment table from the embedded image')
PY
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
old = """        if exec_addr is not None and exec_size:
            extents.append({'module': module, 'segment': '__TEXT_EXEC',
                            'va': int(exec_addr), 'size': int(exec_size)})"""
new = """        image_segments = kext_header_segments(exec_addr)
        if exec_addr is not None and exec_size:
            extents.append({'module': module, 'segment': '__TEXT_EXEC',
                            'va': int(exec_addr), 'size': int(exec_size)})
        for seg_name, seg_va, seg_size in image_segments:
            if seg_name in ('__TEXT_EXEC', '__PAGEZERO'):
                continue
            extents.append({'module': module, 'segment': seg_name, 'va': seg_va, 'size': seg_size})"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: emit all kext segments')
PY
/root/bin/python3 /root/prelink_extents.py --kernelcache /root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed --output /tmp/kernel-extents.json 2>&1 | head -12
