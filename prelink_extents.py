#!/usr/bin/env python3
"""Extract the kext extent table from an iPadOS prelinked kernelcache.

The iPadOS kernelcache carries its kexts as __PRELINK_TEXT / __PLK_TEXT_EXEC / __PLK_DATA_CONST
segments and describes them in __PRELINK_INFO. UniXNU's archive scripts want, per kext:

    {"module": <CFBundleIdentifier>, "segment": "__TEXT_EXEC"|"__DATA_CONST", "va": <int>, "size": <int>}

This module reads that description and writes the bindings layout.
"""
import argparse
import gzip
import json
import plistlib
import sys as _sys
_sys.path.insert(0, '/root')
import plist_lenient
import struct
import zlib
from pathlib import Path

LC_SEGMENT_64 = 0x19


def segments(data):
    ncmds = struct.unpack_from('<I', data, 16)[0]
    offset = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', data, offset)
        if cmd == LC_SEGMENT_64:
            name = data[offset + 8:offset + 24].split(b'\0')[0].decode('utf-8', 'replace')
            vmaddr, vmsize, fileoff, filesize = struct.unpack_from('<QQQQ', data, offset + 24)
            yield name, vmaddr, vmsize, fileoff, filesize
        offset += cmdsize


def read_prelink_info(data):
    for name, _va, _vsz, fileoff, filesize in segments(data):
        if name == '__PRELINK_INFO':
            return data[fileoff:fileoff + filesize]
    raise SystemExit('no __PRELINK_INFO segment')


def decode_info(blob):
    """The blob is gzip, zlib or plain XML; return the plist dictionary."""
    attempts = []
    if blob[:2] == b'\x1f\x8b':
        attempts.append(('gzip', lambda b: gzip.decompress(b)))
    if blob[:1] == b'\x78':
        attempts.append(('zlib', lambda b: zlib.decompress(b)))
    stripped = blob.lstrip()
    if stripped.startswith(b'<dict'):
        # the segment stores the dictionary fragment without prolog or <plist> wrapper
        import re
        end = stripped.rfind(b'</dict>')
        if end > 0:
            stripped = stripped[:end + len(b'</dict>')]
        cleaned = re.sub(rb'<integer>\s*</integer>', b'<integer>0</integer>', stripped)
        cleaned = re.sub(rb'<integer\s*/>', b'<integer>0</integer>', cleaned)
        cleaned = re.sub(rb'<real>\s*</real>', b'<real>0</real>', cleaned)
        wrapped = (b'<?xml version="1.0" encoding="UTF-8"?>\n'
                   b'<plist version="1.0">\n' + cleaned + b'\n</plist>\n')
        attempts.append(('fragment', lambda b: wrapped))
    start = blob.find(b'<?xml')
    if start < 0:
        start = blob.find(b'<plist')
    if start >= 0:
        end = blob.rfind(b'</plist>')
        attempts.append(('xml', lambda b: b[start:end + 8]))
    stripped = blob.lstrip()
    if stripped.startswith(b'<dict') or stripped.startswith(b'<plist'):
        return 'lenient', plist_lenient.loads(stripped)
    for label, fn in attempts:
        try:
            payload = fn(blob)
            if payload.lstrip()[:5] != b'<?xml' and payload.lstrip()[:6] != b'<plist':
                continue
            return label, plistlib.loads(payload)
        except Exception as exc:                                  # noqa: BLE001
            print(f'  {label} attempt failed: {exc}')
    head = blob[:16].hex()
    raise SystemExit(f'cannot decode __PRELINK_INFO; first bytes {head}, size {len(blob)}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernelcache', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--slide', type=lambda text: int(text, 0), default=-0x1000000)
    parser.add_argument('--dump', type=Path, help='write the decoded prelink plist here')
    args = parser.parse_args()

    data = args.kernelcache.read_bytes()
    blob = read_prelink_info(data)
    print(f'__PRELINK_INFO: {len(blob)} bytes, first {blob[:8].hex()}')
    how, plist = decode_info(blob)
    print(f'decoded as {how}; top-level keys: {list(plist)[:5]}')
    if args.dump:
        args.dump.write_bytes(plistlib.dumps(plist))

    prelink = {name: (vmaddr, vmsize, fileoff, filesize) for name, vmaddr, vmsize, fileoff, filesize in segments(data)}
    text_base = prelink.get('__PRELINK_TEXT')

    def kext_header_segments(exec_addr):
        """Each kext image sits at its load address inside __PRELINK_TEXT; its own LC_SEGMENT_64
        commands carry the final segment addresses."""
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
                name = data[offset + 8:offset + 24].split(b'\0')[0].decode('utf-8', 'replace')
                seg_va, seg_size = struct.unpack_from('<QQ', data, offset + 24)
                if seg_va >= 0xfffffff000000000 and seg_size:
                    found.append((name, seg_va, seg_size))
            offset += cmdsize
        return found

    entries = plist.get('_PrelinkInfoDictionary') or []
    print(f'kext entries: {len(entries)}')
    extents = []
    for entry in entries:
        module = entry.get('CFBundleIdentifier')
        if not module:
            continue
        exec_addr = entry.get('_PrelinkExecutableLoadAddr')
        exec_size = entry.get('_PrelinkExecutableSize')
        kmod_addr = entry.get('_PrelinkKmodInfo')
        image_segments = kext_header_segments(exec_addr)
        if exec_addr is not None and exec_size:
            extents.append({'module': module, 'segment': '__TEXT_EXEC',
                            'va': int(exec_addr), 'size': int(exec_size)})
        for seg_name, seg_va, seg_size in image_segments:
            if seg_name in ('__TEXT_EXEC', '__PAGEZERO'):
                continue
            extents.append({'module': module, 'segment': seg_name, 'va': seg_va, 'size': seg_size})
        data_addr = entry.get('_PrelinkDataLoadAddr') or entry.get('_PrelinkLinkState')
        data_size = entry.get('_PrelinkDataSize')
        if data_addr is not None and data_size:
            extents.append({'module': module, 'segment': '__DATA_CONST',
                            'va': int(data_addr), 'size': int(data_size)})
        del kmod_addr
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps({'slide': args.slide, 'extents': extents}, indent=1) + '\n')
    print(f'wrote {len(extents)} extents for {len({e["module"] for e in extents})} modules -> {args.output}')
    key = [e for e in extents if e['module'] == 'com.apple.iokit.IOStorageFamily']
    print('IOStorageFamily:', [(e['segment'], hex(e['va']), hex(e['size'])) for e in key])


if __name__ == '__main__':
    main()
