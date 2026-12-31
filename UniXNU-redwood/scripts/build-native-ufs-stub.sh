#!/bin/bash
# NativeUfs bring-up stub: the kernel links, storage is not published.
set -eu
tree="${1:-}"
if [ -z "$tree" ]; then tree=.; fi
out="$tree/build/native-ufs"
mkdir -p "$out"
cat > "$out/native_ufs_stub.c" <<'C'
#include <stdint.h>
#include <stddef.h>

volatile uint64_t native_ufs_verified_blocks = 0;
volatile uint64_t native_ufs_shutdown_complete = 1;

int native_ufs_probe(void *provider) { (void)provider; return 0; }
int native_ufs_start(void *provider) { (void)provider; return 0; }
void native_ufs_dump_stats(void) { }

int native_ufs_store_mode(void) { return 0; }
void *native_ufs_store_open(void) { return 0; }
int native_ufs_store_read(void) { return -1; }
int native_ufs_store_write(void) { return -1; }
int native_ufs_store_sync(void) { return -1; }
int native_ufs_store_gpt_check(void) { return -1; }

int native_ufs_log_open(void) { return -1; }
int native_ufs_log_write(void) { return -1; }
int native_ufs_log_sync(void) { return -1; }
int native_ufs_log_panic_write(void) { return -1; }
C
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
    "$out/native_ufs_stub.c" -o "$out/NativeUfs.o"
rm -f "$out/libNativeUfs.a"
xcrun ar rcs "$out/libNativeUfs.a" "$out/NativeUfs.o"
printf '[]\n' > "$out/bindings.json"
echo "$out/libNativeUfs.a"
