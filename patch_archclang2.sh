#!/bin/bash
F=/root/UniXNU/scripts/build-arm-driver.py
python3 - "$F" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
if 'UNIXNU_ARCHIVE_DROP' in s:
    print('already patched'); raise SystemExit(0)
old = """swap = os.environ.get('UNIXNU_ARCHIVE_CLANG')
if swap:
    command = [swap if ('/llvm/bin/clang' in str(token) or str(token).endswith('/clang-24')) else token
               for token in command]
"""
new = """swap = os.environ.get('UNIXNU_ARCHIVE_CLANG')
if swap:
    # UNIXNU_ARCHIVE_DROP: upstream clang rejects Apple-only flags, so drop them (and their operands) too.
    drop_flags = {'-fc++-static-destructors', '-fptrauth-function-pointer-type-discrimination',
                  '-mno-implicit-sme', '-Xclang'}
    kept, skip_next = [], False
    for token in command:
        text = str(token)
        if skip_next:
            skip_next = False
            continue
        if text in drop_flags:
            skip_next = text in ('-Xclang',)
            continue
        if text.startswith('-fc++-static-destructors='):
            continue
        if text == '-mllvm':
            skip_next = True
            continue
        kept.append(swap if ('/llvm/bin/clang' in text or text.endswith('/clang-24')) else token)
    command = kept
"""
assert old in s, 'anchor missing'
io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
print('patched: flag filter for the swap compiler')
PY
python3 -c "import ast,io;ast.parse(io.open('$F',encoding='utf-8').read());print('syntax ok')"
