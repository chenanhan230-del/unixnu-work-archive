#!/bin/bash
python3 - <<'PY'
import io
p = '/root/linkinfo2.py'
s = io.open(p, encoding='utf-8').read()
s = s.replace("plist = plistlib.loads(blob)",
"""trimmed = blob.rstrip(b'\\x00')
print('blob', len(blob), 'trimmed', len(trimmed))
plist = None
for candidate in (trimmed, blob):
    try:
        plist = plistlib.loads(candidate)
        break
    except Exception as exc:
        print('parse attempt failed:', exc)
if plist is None:
    raise SystemExit('cannot parse __LINKINFO')""")
io.open(p, 'w', encoding='utf-8').write(s)
print('patched')
PY
/root/bin/python3 /root/linkinfo2.py 2>&1 | head -16
