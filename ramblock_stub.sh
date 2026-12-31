#!/bin/bash
set -eu
D=/root/UniXNU-redwood
mkdir -p "$D/kits/redwood/stub"
cat > "$D/kits/redwood/stub/native_ram_block_stub.c" <<'EOF'
/* Bring-up stand-in for the RAM data volume provider. The real archive seeds the Data
 * volume from the IPSW; without it the kernel boots but cannot mount the data volume. */
#include <stdint.h>
#include <stddef.h>

int native_ram_block_volume_seed(void *volume, void *callback) { (void)volume; (void)callback; return -1; }
int native_ram_block_gpu_addon(void) { return -1; }
void native_ram_block_dump_stats(void) { }
EOF
cat > "$D/scripts/build-native-ram-block-stub.sh" <<'EOF'
#!/bin/bash
set -eu
tree=${1:-.}
out="$tree/build/native-ram-block"
mkdir -p "$out"
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    "$tree/kits/redwood/stub/native_ram_block_stub.c" -o "$out/native_ram_block_stub.o"
rm -f "$out/libNativeRamBlock.a"
xcrun ar rcs "$out/libNativeRamBlock.a" "$out/native_ram_block_stub.o"
echo "$out/libNativeRamBlock.a"
EOF
chmod +x "$D/scripts/build-native-ram-block-stub.sh"
python3 - <<'PY'
import pathlib
b = pathlib.Path('/root/UniXNU-redwood/board.toml')
t = b.read_text()
if 'build-native-ram-block-stub.sh' not in t:
    t = t.replace('  "build-verified-root-stub.sh",\n',
                  '  "build-verified-root-stub.sh",\n  "build-native-ram-block-stub.sh",\n', 1)
    b.write_text(t)
    print('stub archive wired in')
else:
    print('already wired')
PY
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
