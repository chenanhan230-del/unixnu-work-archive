#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
old = """        wrapped = (b'<?xml version="1.0" encoding="UTF-8"?>\\n'
                   b'<plist version="1.0">\\n' + stripped + b'\\n</plist>\\n')"""
new = """        import re
        cleaned = re.sub(rb'<integer>\\s*</integer>', b'<integer>0</integer>', stripped)
        wrapped = (b'<?xml version="1.0" encoding="UTF-8"?>\\n'
                   b'<plist version="1.0">\\n' + cleaned + b'\\n</plist>\\n')"""
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: empty <integer> sanitised')
PY
/root/bin/python3 /root/prelink_extents.py --kernelcache /root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed --output /tmp/kernel-extents.json 2>&1 | head -14
