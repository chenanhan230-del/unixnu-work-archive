#!/bin/bash
python3 - <<'PY'
import io
p = '/root/bisect_flags.py'
s = io.open(p, encoding='utf-8').read()
old = """record = json.loads(RECORD.read_text())
if isinstance(record, list):
    record = record[0]
command = [str(x) for x in record['command']]
cwd = record.get('directory') or str(BASE)"""
new = """record = json.loads(RECORD.read_text())
if isinstance(record, list) and record and all(isinstance(x, str) for x in record):
    command = [str(x) for x in record]
    cwd = str(BASE)
else:
    if isinstance(record, list):
        record = record[0]
    command = [str(x) for x in record['command']]
    cwd = record.get('directory') or str(BASE)"""
assert old in s
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched')
PY
/root/bin/python3 /root/bisect_flags.py 2>&1 | head -25
