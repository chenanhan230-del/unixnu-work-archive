#!/usr/bin/env python3
"""Generate the IOStorageFamily import bindings that NativeUfsBlock needs.

NativeUfsBlock inherits IOBlockStorageDevice, which lives in the prelinked IOStorageFamily
image and therefore has no link-time symbol in the kernel. build-native-storage-bindings.py
already solves exactly this: it reads the prelinked layout, finds which storage imports the
compiled object actually references, emits `.set name, address` bindings for them, and
re-archives libNativeUfs.a as NativeUfs.o + bindings. This step just wires it into the
archive list.

Which kernel image matters: it must be the one the kernel link actually produced
(<out>/kernel/kernel.macho plus <out>/kernel/kernel.json). The reduced copy under
tree/.cache/firmware/redwood-inputs/ has no IOStorageFamily vtables in it, so the resolver
finds zero abstract-block candidates and aborts. That mismatch is what made this step fail
while the resolver itself was fine.

Bootstrap note: on a cold tree the kernel has not been linked yet, so there is no
kernel.macho to read. Rather than fail the whole build, skip with a warning; the next pass
reads the image the previous pass produced.
"""
# UNIXNU_CACHED_BINDINGS: reuse last pass
import argparse
import subprocess
import sys
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument('--tree', default='.')
args = parser.parse_args()

tree = Path(args.tree).resolve()
out = tree / 'build/native-ufs'
obj = out / 'NativeUfs.o'

if not obj.exists():
    sys.exit(f'build-native-ufs-bindings: {obj} is missing; run the NativeUfs build first')

kernel = tree.parent / 'kernel' / 'kernel.macho'
layout = tree.parent / 'kernel' / 'kernel.json'

if not kernel.exists() or not layout.exists():
    cached = out / 'original-storage-bindings.o'
    if not kernel.exists() and cached.exists() and layout.exists():
        print('build-native-ufs-bindings: WARNING: kernel image missing; reusing '
              f'{cached.name} from the last pass')
        archive = out / 'libNativeUfs.a'
        archive.unlink(missing_ok=True)
        subprocess.run(['xcrun', 'ar', 'rcs', str(archive), str(obj), str(cached)], check=True)
        print('build-native-ufs-bindings: REUSED (bindings from cache)')
        sys.exit(0)
    print('build-native-ufs-bindings: WARNING: no linked kernel image at '
          f'{kernel} yet; skipping bindings for this pass.')
    print('build-native-ufs-bindings: SKIPPED (run the build again once the kernel is linked)')
    sys.exit(0)


if not kernel.exists():
    cached = out / 'original-storage-bindings.o'
    if cached.exists() and layout.exists():
        print('build-native-ufs-bindings: WARNING: kernel image missing; reusing '
              f'{cached.name} from the last pass')
        archive = out / 'libNativeUfs.a'
        archive.unlink(missing_ok=True)
        subprocess.run(['xcrun', 'ar', 'rcs', str(archive), str(obj), str(cached)], check=True)
        print('build-native-ufs-bindings: REUSED (bindings from cache)')
        sys.exit(0)

command = [
    sys.executable, str(tree / 'scripts/build-native-storage-bindings.py'),
    '--kernel', str(kernel),
    '--layout', str(layout),
    '--object', str(obj),
    '--class-name', 'NativeUfsBlock',
    '--archive-name', 'NativeUfs',
    '--output', str(out),
]
print('+', ' '.join(command))
result = subprocess.run(command, cwd=str(tree))
sys.exit(result.returncode)
