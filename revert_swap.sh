#!/bin/bash
# the swap compiler lacks Apple-only ABI flags, so keep the pinned clang for every archive
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/kretry.sh')
s = p.read_text()
if 'UNIXNU_ARCHIVE_CLANG=' in s:
    s = '\n'.join(('#' + l if l.startswith('export UNIXNU_ARCHIVE_CLANG=') else l) for l in s.splitlines()) + '\n'
    p.write_text(s)
    print('kretry.sh: archive clang swap disabled')
else:
    print('nothing to disable')
PY
grep -n 'UNIXNU_ARCHIVE_CLANG' /root/kretry.sh || true
grep -n 'UNIXNU_CROSS_CLANG' /root/kretry.sh || true
# restore the pinned cross clang as the default too
python3 - <<'PY'
import io, pathlib
p = pathlib.Path('/root/unixnu-toolchain/CommandLineTools/usr/bin/clang')
s = io.open(p, encoding='utf-8').read()
s = s.replace('real="${CROSS_CLANG:-/usr/lib/llvm-18/bin/clang}"  # UNIXNU_LOCAL: clang-24 (assertions) crashes on some archive sources',
              'real="${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}"')
io.open(p, 'w', encoding='utf-8').write(s)
print('clt/bin/clang restored to the pinned toolchain')
PY
