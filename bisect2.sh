#!/bin/bash
python3 - <<'PY'
import io
p = '/root/bisect_flags.py'
s = io.open(p, encoding='utf-8').read()
s = s.replace("""record = json.loads(RECORD.read_text())
command = [str(x) for x in record['command']]
cwd = record.get('directory') or str(BASE)""",
"""record = json.loads(RECORD.read_text())
if isinstance(record, list):
    record = record[0]
command = [str(x) for x in record['command']]
cwd = record.get('directory') or str(BASE)""")
io.open(p, 'w', encoding='utf-8').write(s)
print('patched record handling')
PY
/root/bin/python3 /root/bisect_flags.py 2>&1 | head -25
