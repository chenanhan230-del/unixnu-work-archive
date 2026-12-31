#!/bin/bash
# Bring-up stub archive: hooks of the dropped components plus the AES accelerator class and the
# C++/PGO entry points; any symbol still missing is stubbed from build/bringup-stub/generated_stubs.c.
set -eu
tree="${1:-}"
if [ -z "$tree" ]; then tree=.; fi
out="$tree/build/bringup-stub"
mkdir -p "$out"
cat > "$out/bringup_stub.c" <<'C'
#include <stdint.h>
#include <stddef.h>

/* GPU profile hooks referenced by the display and boot-log drivers. They are stubbed
 * only while the real Adreno6xx archive is absent: that archive defines them itself and
 * is linked with -force_load, so a second definition is a duplicate-symbol link error.
 * build-adreno6xx.sh drops it at build/native-adreno/libNativeAdreno.a. */
#if !NATIVE_ADRENO_PRESENT
void native_adreno_gpu_profile_start(void) { }
void native_adreno_gpu_profile_stop(void) { }
void native_adreno_gpu_profile_dump(void) { }
void native_adreno_metal_dump_stats(void) { }
int native_adreno_surface_acquire_read(void) { return -1; }
int native_adreno_surface_release_read(void) { return -1; }
int native_adreno_surface_read_status(void) { return -1; }
int native_adreno_surface_profile_capture(void) { return -1; }
#endif

/* A C++ class object (data) some code takes the address of. It must not be a
 * function: OSMetaClass reads className at +0x18 and walks superClass at +0x10, so a
 * code address here walks instruction bytes as pointers. */
struct osmeta_object_stub { uint64_t words[16]; };
struct osmeta_object_stub IOAESAccelerator_gMetaClass
    __asm__("__ZN16IOAESAccelerator10gMetaClassE") __attribute__((aligned(16))) = { { 0 } };

/* C++ runtime and PGO entry points the kernel does not carry in a bring-up build */
int __cxa_atexit(void (*handler)(void *), void *argument, void *dso) { (void)handler; (void)argument; (void)dso; return 0; }
uint64_t __llvm_profile_get_size_for_buffer_internal(void) { return 0; }
int __llvm_profile_write_buffer_internal(void *buffer) { (void)buffer; return 0; }
C
clang=${CROSS_CLANG:-/opt/unixnu-linux/llvm/bin/clang}
# The real GPU archive supplies the native_adreno_* hooks; stubbing them too would collide.
if [ -f "$tree/build/native-adreno/libNativeAdreno.a" ]; then adreno_def=1; else adreno_def=0; fi
"$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 \
    -DNATIVE_ADRENO_PRESENT=$adreno_def -c "$out/bringup_stub.c" -o "$out/bringup_stub.o"
objects="$out/bringup_stub.o"
if [ -f "$out/generated_stubs.c" ]; then
    "$clang" -target arm64-apple-ios17.0 -mkernel -ffreestanding -fno-builtin -O2 -c \
        "$out/generated_stubs.c" -o "$out/generated_stubs.o"
    objects="$objects $out/generated_stubs.o"
fi
rm -f "$out/libBringupStub.a"
# shellcheck disable=SC2086
xcrun ar rcs "$out/libBringupStub.a" $objects
echo "$out/libBringupStub.a"
