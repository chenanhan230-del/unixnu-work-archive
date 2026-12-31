#!/bin/bash
# NativeUfs is a real IOKit C++ TU, so build it exactly the way the kernel build does:
# build-arm-driver.py replays the recorded IOPlatformExpert.cpo.json command from its own
# per-subsystem DEVELOPMENT directory.  That is what makes "-include meta_features.h" and
# "-I ." resolve, and the pinned Apple clang is what knows __builtin_xnu_type_summary.
# Do not set UNIXNU_ARCHIVE_CLANG here: a stock LLVM lacks that builtin and every
# libkern/kalloc type check collapses into "T does not refer to a value".
exec python3 "$(dirname "$0")/build-arm-driver.py" NativeUfs "$@"
