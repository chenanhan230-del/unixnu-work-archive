#!/bin/bash
# NativeUfs bring-up stub: the kernel links, storage is not published.
cat > /root/UniXNU-redwood/scripts/build-native-ufs-stub.sh <<'EOF'
#!/bin/bash
set -eu
tree=${1:-.}
out="$tree/build/native-ufs"
mkdir -p "$out"
cat > "$out/native_ufs_stub.c" <<'C'
#include <stdint.h>
#include <stddef.h>

volatile uint64_t native_ufs_verified_blocks = 0;
int native_ufs_probe(void *provider) { (void)provider; return 0; }
int native_ufs_start(void *provider) { (void)provider; return 0; }
void native_ufs_dump_stats(void) { }
C
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    "$out/native_ufs_stub.c" -o "$out/NativeUfs.o"
rm -f "$out/libNativeUfs.a"
xcrun ar rcs "$out/libNativeUfs.a" "$out/NativeUfs.o"
printf '{"bindings": {}}\n' > "$out/bindings.json"
echo "$out/libNativeUfs.a"
EOF
chmod +x /root/UniXNU-redwood/scripts/build-native-ufs-stub.sh

# the RAM block stub needs the same bindings file
python3 - <<'PY'
import pathlib
p = pathlib.Path('/root/UniXNU-redwood/scripts/build-native-ram-block-stub.sh')
s = p.read_text()
if 'bindings.json' not in s:
    s = s.replace('echo "$out/libNativeRamBlock.a"',
                  'printf \'{"bindings": {}}\\n\' > "$out/bindings.json"\necho "$out/libNativeRamBlock.a"')
    p.write_text(s)
    print('ram-block stub writes bindings.json')
PY

python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if '"build-arm-driver.py NativeUfs",' in t:
    t = t.replace('  "build-arm-driver.py NativeUfs",\n', '  "build-native-ufs-stub.sh",\n', 1)
    b.write_text(t)
    print('NativeUfs switched to the bring-up stub')
else:
    print('NativeUfs entry not in the expected form')
PY
grep -n 'native-ufs\|NativeUfs' /root/UniXNU-redwood/board.toml | head -3
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
