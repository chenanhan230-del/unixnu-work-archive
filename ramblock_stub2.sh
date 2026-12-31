#!/bin/bash
cat > /root/UniXNU-redwood/scripts/build-native-ram-block-stub.sh <<'EOF'
#!/bin/bash
# Bring-up stand-in for the RAM data volume provider: the kernel links, but no data volume is seeded.
set -eu
tree=${1:-.}
out="$tree/build/native-ram-block"
mkdir -p "$out"
cat > "$out/native_ram_block_stub.c" <<'C'
#include <stdint.h>
#include <stddef.h>

int native_ram_block_volume_seed(void *volume, void *callback) { (void)volume; (void)callback; return -1; }
int native_ram_block_gpu_addon(void) { return -1; }
void native_ram_block_dump_stats(void) { }
C
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    "$out/native_ram_block_stub.c" -o "$out/native_ram_block_stub.o"
rm -f "$out/libNativeRamBlock.a"
xcrun ar rcs "$out/libNativeRamBlock.a" "$out/native_ram_block_stub.o"
echo "$out/libNativeRamBlock.a"
EOF
chmod +x /root/UniXNU-redwood/scripts/build-native-ram-block-stub.sh
cd /root/UniXNU && setsid nohup /root/kretry.sh > /tmp/kretry.log 2>&1 < /dev/null &
sleep 100
/root/ktail.sh /tmp/k1.log 6
