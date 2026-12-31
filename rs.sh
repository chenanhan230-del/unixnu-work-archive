#!/bin/bash
# Rebuild the bring-up stub archive by hand: the kernel build does not re-run
# scripts/build-bringup-stub.sh, so a stub edit only takes effect here.
set -eu
export PATH=/usr/lib/llvm-18/bin:/usr/bin:/bin
tree=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
kit=/root/UniXNU-redwood/kits/redwood/stub
out=$tree/build/bringup-stub
clang=/root/llvm-rel/bin/clang

[ -x "$clang" ] || clang=$(command -v clang)

# The two initializers are referenced by registration code whose own translation
# unit is not built; stub them as functions, as the previously bootable build did.
python3 - "$kit/generated_stubs.c" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
add = ''
for i, name in ((13, '__GLOBAL__sub_I_NativeKeyStoreEvents.cpp'), (14, '__GLOBAL__sub_I_NativeLegacyDisplay.cpp')):
    if name not in s:
        add += f'uint64_t stub_{i}(void) __asm__("{name}");\nuint64_t stub_{i}(void) {{ return 0; }}\n\n'
if add:
    open(p, 'w').write(s.rstrip() + '\n\n' + add.rstrip() + '\n')
    print('restored', add.count('__asm__'), 'initializer stubs')
PY

cp "$kit/generated_stubs.c" "$out/generated_stubs.c"

"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 \
    -c "$out/bringup_stub.c" -o "$out/bringup_stub.o"
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 \
    -c "$out/generated_stubs.c" -o "$out/generated_stubs.o"
rm -f "$out/libBringupStub.a"
llvm-ar rcs "$out/libBringupStub.a" "$out/bringup_stub.o" "$out/generated_stubs.o"
echo "== archive symbols =="
llvm-nm --defined-only "$out/libBringupStub.a" | grep -E "gMetaClass|completeAES|GLOBAL__sub" || true
