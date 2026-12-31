#!/bin/bash
python3 - <<'PY'
import io
p = '/root/vtable_scan.py'
s = io.open(p, encoding='utf-8').read()
s = s.replace("""segments = {s['name']: s for s in image['segments']}""",
              """segments = {s['name']: s for s in image['segments']}""")
s = s.replace("""print(f'{name}: va={s["vmaddr"]:#x} size={s["vmsize"]:#x}')""",
              """print(f'{name}: va={s["va"]:#x} size={s["size"]:#x} fileoff={s["fileoff"]:#x}')""")
s = s.replace("""target = segments['__PLK_DATA_CONST']
offset = np.backed_offset(image['segments'], target['vmaddr'], target['vmsize'], len(data))
blob = data[offset:offset + target['vmsize']]""",
              """target = segments['__PLK_DATA_CONST']
offset = target['fileoff']
blob = data[offset:offset + target['size']]""")
s = s.replace("""        found.append((target['vmaddr'] + at, pointers))""",
              """        found.append((target['va'] + at, pointers))""")
io.open(p, 'w', encoding='utf-8').write(s)
print('patched to the helper segment shape')
PY
/root/bin/python3 /root/vtable_scan.py 2>&1 | head -16
