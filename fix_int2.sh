#!/bin/bash
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
old = """        import re
        cleaned = re.sub(rb'<integer>\\s*</integer>', b'<integer>0</integer>', stripped)"""
new = """        import re
        end = stripped.rfind(b'</dict>')
        if end > 0:
            stripped = stripped[:end + len(b'</dict>')]
        cleaned = re.sub(rb'<integer>\\s*</integer>', b'<integer>0</integer>', stripped)
        cleaned = re.sub(rb'<integer\\s*/>', b'<integer>0</integer>', cleaned)
        cleaned = re.sub(rb'<real>\\s*</real>', b'<real>0</real>', cleaned)"""
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: truncate at last </dict> and sanitise empties')
PY
/root/bin/python3 /root/prelink_extents.py --kernelcache /root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed --output /tmp/kernel-extents.json 2>&1 | head -14
