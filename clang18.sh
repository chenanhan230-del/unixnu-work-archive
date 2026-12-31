#!/bin/bash
C=/root/unixnu-toolchain/CommandLineTools/usr/bin/clang
python3 - "$C" <<'PY'
import io, sys
p = sys.argv[1]
s = io.open(p, encoding='utf-8').read()
old = 'real="${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}"'
new = 'real="${CROSS_CLANG:-/usr/lib/llvm-18/bin/clang}"  # UNIXNU_LOCAL: clang-24 (assertions) crashes on some archive sources'
if old not in s:
    print('anchor missing or already patched')
else:
    io.open(p, 'w', encoding='utf-8').write(s.replace(old, new, 1))
    print('clt/bin/clang now defaults to LLVM 18')
PY
grep -n 'real=' "$C" | head -2
