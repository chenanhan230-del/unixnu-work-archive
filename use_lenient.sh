#!/bin/bash
cp "/mnt/d/SteamLibrary/工作区/tmp/plist_lenient.py" /root/plist_lenient.py
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/prelink_extents.py')
s = io.open(p, encoding='utf-8').read()
if 'plist_lenient' in s:
    print('already wired'); raise SystemExit(0)
s = s.replace("import plistlib\n", "import plistlib\nimport sys as _sys\n_sys.path.insert(0, '/root')\nimport plist_lenient\n", 1)
old = """    for label, fn in attempts:"""
new = """    stripped = blob.lstrip()
    if stripped.startswith(b'<dict') or stripped.startswith(b'<plist'):
        return 'lenient', plist_lenient.loads(stripped)
    for label, fn in attempts:"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('wired lenient parser')
PY
/root/bin/python3 /root/prelink_extents.py --kernelcache /root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed --output /tmp/kernel-extents.json 2>&1 | head -14
