#!/bin/bash
# Give Mu_Basecore the submodule contents it expects (the same ones the UniXNU build already fetched).
set -eu
FEED=/root/UniXNU/out/feeds/mu_basecore-8f10084c
BASE=/root/uefi-work/Mu-Silicium/Mu_Basecore

copy_tree() { # copy_tree <src> <dst>
    src=$1; dst=$2
    if [ -d "$dst" ] && [ -n "$(ls -A "$dst" 2>/dev/null)" ]; then
        echo "have $dst"
        return
    fi
    mkdir -p "$dst"
    cp -a "$src/." "$dst/"
    echo "filled $dst"
}

copy_tree "$FEED/MdePkg/Library/MipiSysTLib/mipisyst" "$BASE/MdePkg/Library/MipiSysTLib/mipisyst"
copy_tree "$FEED/MdeModulePkg/Library/BrotliCustomDecompressLib/brotli" "$BASE/MdeModulePkg/Library/BrotliCustomDecompressLib/brotli"
copy_tree "$FEED/MdePkg/Library/BaseFdtLib/libfdt" "$BASE/MdePkg/Library/BaseFdtLib/libfdt"
copy_tree "$FEED/SecurityPkg/DeviceSecurity/SpdmLib/libspdm" "$BASE/SecurityPkg/DeviceSecurity/SpdmLib/libspdm"
copy_tree "$FEED/MdeModulePkg/Universal/RegularExpressionDxe/oniguruma" "$BASE/MdeModulePkg/Universal/RegularExpressionDxe/oniguruma"
