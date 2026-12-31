#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
old = """    start = blob.find(b'<?xml')"""
new = """    stripped = blob.lstrip()
    if stripped.startswith(b'<dict'):
        # the segment stores the dictionary fragment without prolog or <plist> wrapper
        wrapped = (b'<?xml version="1.0" encoding="UTF-8"?>\\n'
                   b'<plist version="1.0">\\n' + stripped + b'\\n</plist>\\n')
        attempts.append(('fragment', lambda b: wrapped))
    start = blob.find(b'<?xml')"""
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: fragment wrapper')
PY
/root/bin/python3 /root/prelink_extents.py --kernelcache /root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed --output /tmp/kernel-extents.json 2>&1 | head -14
