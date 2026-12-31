#!/bin/bash
# NativeRamBlock bring-up stub: no data volume is seeded.
set -eu
tree="${1:-}"
if [ -z "$tree" ]; then tree=.; fi
out="$tree/build/native-ram-block"
mkdir -p "$out"
cat > "$out/native_ram_block_stub.c" <<'C'
#include <stdint.h>
#include <stddef.h>

int native_ram_block_volume_seed(void *volume, void *callback) { (void)volume; (void)callback; return -1; }
int native_ram_block_gpu_addon(void) { return -1; }
void native_ram_block_dump_stats(void) { }
int native_ram_block_shutdown(void) { return -1; }
C
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    "$out/native_ram_block_stub.c" -o "$out/NativeRamBlock.o"
cp -f "$out/NativeRamBlock.o" "$out/native_ram_block_stub.o"
rm -f "$out/libNativeRamBlock.a"
xcrun ar rcs "$out/libNativeRamBlock.a" "$out/NativeRamBlock.o"
printf '[]\n' > "$out/bindings.json"
echo "$out/libNativeRamBlock.a"
