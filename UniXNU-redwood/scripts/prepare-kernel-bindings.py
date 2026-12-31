#!/usr/bin/env python3
"""Build the bindings layout (kernel.json) from an iPadOS kernelcache Mach-O fileset.

UniXNU's archive scripts read two things from this file:

    layout["slide"]     the KASLR slide of the target kernelcache (integer)
    layout["extents"]   one entry per kext segment of the fileset:
                        {"module": "com.apple.iokit.IOStorageFamily",
                         "segment": "__TEXT_EXEC", "va": <int>, "size": <int>}

The kernelcache is a Mach-O whose LC_FILESET_ENTRY commands point at per-kext Mach-O
images; each of those carries the usual LC_SEGMENT_64 set.
"""
import argparse
import json
import struct
import sys
from pathlib import Path

LC_SEGMENT_64 = 0x19
LC_FILESET_ENTRY = 0x35
MH_MAGIC_64 = 0xFEEDFACF


def read_image(data, base):
    magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags, _res = struct.unpack_from(
        '<IiiIIIII', data, base)
    if magic != MH_MAGIC_64:
        raise SystemExit(f'not a 64-bit Mach-O at {base:#x}: magic {magic:#x}')
    commands = []
    offset = base + 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', data, offset)
        commands.append((cmd, cmdsize, offset))
        offset += cmdsize
    return filetype, commands


def segments(data, base, commands):
    for cmd, cmdsize, offset in commands:
        if cmd != LC_SEGMENT_64:
            continue
        segname = data[offset + 8:offset + 24].split(b'\0')[0].decode('utf-8', 'replace')
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', data, offset + 24)
        yield segname, vmaddr, vmsize, fileoff, filesize


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernelcache', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--slide', type=lambda text: int(text, 0), default=-0x1000000)
    args = parser.parse_args()

    data = args.kernelcache.read_bytes()
    filetype, commands = read_image(data, 0)
    extents = []
    entries = 0
    for cmd, cmdsize, offset in commands:
        if cmd != LC_FILESET_ENTRY:
            continue
        vmaddr, fileoff = struct.unpack_from('<QQ', data, offset + 8)
        string_offset = struct.unpack_from('<I', data, offset + 24)[0]
        module = data[offset + string_offset:offset + cmdsize].split(b'\0')[0].decode()
        entries += 1
        try:
            _ftype, kext_commands = read_image(data, fileoff)
        except SystemExit:
            continue
        for segname, seg_vmaddr, vmsize, _fileoff, _filesize in segments(data, fileoff, kext_commands):
            if segname in ('__PAGEZERO',):
                continue
            extents.append({'module': module, 'segment': segname,
                            'va': seg_vmaddr, 'size': vmsize})
    if not extents:
        raise SystemExit('no kext segments found: is this a fileset kernelcache?')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps({'slide': args.slide, 'extents': extents}, indent=1) + '\n')
    modules = sorted({entry['module'] for entry in extents})
    print(f'{entries} fileset entries, {len(extents)} segments, {len(modules)} modules -> {args.output}')
    for wanted in ('com.apple.iokit.IOStorageFamily', 'com.apple.driver.AppleMobileFileIntegrity'):
        hit = [e for e in extents if e['module'] == wanted]
        print(f'  {wanted}: {len(hit)} segments {[h["segment"] for h in hit][:6]}')


if __name__ == '__main__':
    main()
