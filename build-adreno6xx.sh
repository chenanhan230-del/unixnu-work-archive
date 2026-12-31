#!/bin/bash
# Build the Adreno6xx kernel driver with the Mach-O surgery shim in front of PATH.
#
# Notes on the arguments, all learned the hard way:
#   --tree    is the PLATFORM build tree (it needs build/xnu/ios-obj/... compile recipes), not the
#             device repository.
#   --driver  the device repository's Adreno6xx sources.
#   --package the device repository's package/ (T733GpuResources.cpp, T733GpuStartup.c).
#   --layout  the REDWOOD bindings; the script's default points at the T733 tablet's cache, which
#             does not exist for this device.
#   PATH      a shim that performs --remove-section/--globalize-symbol itself, because Ubuntu's
#             llvm-objcopy cannot read Mach-O at all.
set -uo pipefail
TREE=/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree
REPO=/root/UniXNU-redwood
export PATH=/root/bin/objcopy-shim:$PATH
export CCC_OVERRIDE_OPTIONS="# +-Wno-missing-designated-field-initializers +-Wno-unused-but-set-global"
cd "$REPO" || exit 1
python3 scripts/build-adreno6xx.py \
    --tree "$TREE" \
    --driver "$REPO/drivers/Adreno6xx" \
    --package "$REPO/package" \
    --layout "$REPO/.cache/firmware/redwood-inputs/bindings/kernel.json"
echo "build rc=$?"
