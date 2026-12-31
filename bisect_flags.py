#!/usr/bin/env python3
"""Replay the recorded NativeUfs compile with a few flag variations to find what makes the pinned clang crash."""
import json
import subprocess
import sys
from pathlib import Path

BASE = Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree')
RECORD = BASE / 'build/native-ufs/compile-command.json'
record = json.loads(RECORD.read_text())
if isinstance(record, list) and record and all(isinstance(x, str) for x in record):
    command = [str(x) for x in record]
    cwd = str(BASE)
else:
    if isinstance(record, list):
        record = record[0]
    command = [str(x) for x in record['command']]
    cwd = record.get('directory') or str(BASE)

OUT = '/tmp/ufs-variant.o'


def drop(flags):
    out, skip = [], False
    for token in command:
        if skip:
            skip = False
            continue
        if token in flags:
            if token in ('-mllvm', '-I', '-D', '-isystem', '-include'):
                skip = True
            continue
        if any(token.startswith(f + '=') for f in flags):
            continue
        out.append(token)
    return out


def repl(old, new):
    return [new if t == old else t for t in command]


variants = {
    'syntax only (no -c)': [t for t in command if t != '-c'] + ['-fsyntax-only'],
    'emit-llvm O0': [t for t in command if t != '-c'] + ['-emit-llvm', '-O0'],
    'base (expect crash)': command,
    'drop -fapple-kext': drop({'-fapple-kext'}),
    'drop -mllvm': drop({'-mllvm'}),
    'std=gnu++20': repl('-std=gnu++2b', '-std=gnu++20'),
    'syntax only': command + ['-fsyntax-only'],
}

def normalise(cmd):
    out, skip = [], False
    for token in cmd:
        if skip:
            skip = False
            continue
        if token == '-o':
            skip = True
            continue
        out.append(token)
    return out + ['-o', OUT]


for label, cmd in variants.items():
    cmd = normalise(cmd)
    result = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    tail = (result.stderr or '').strip().splitlines()
    signal_line = next((l for l in tail if 'failed due to signal' in l), '')
    err_count = sum(1 for l in tail if ' error: ' in l or 'fatal error' in l)
    status = 'CRASH' if signal_line else ('errors' if result.returncode else 'OK')
    print(f'{label:26s} rc={result.returncode:4d} {status:8s} diagnostics={err_count}')
    if signal_line:
        print('   ', signal_line.strip()[:110])
    elif tail:
        print('   ', tail[0].strip()[:110])
    sys.stdout.flush()
