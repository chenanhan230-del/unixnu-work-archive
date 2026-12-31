#!/usr/bin/env python3
import pathlib
import sys

sys.path.insert(0, '/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/kits/NativePrelink')
import native_prelink as np

data = pathlib.Path('/root/UniXNU-redwood/.cache/firmware/redwood-inputs/kernelcache.decompressed').read_bytes()
image = np.macho(data)
print('image keys:', list(image.keys()))
print('first segment:', image['segments'][0])
print('segment count:', len(image['segments']))
