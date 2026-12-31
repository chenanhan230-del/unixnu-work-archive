#!/usr/bin/env python3
"""Use stage 36 (the stage the console shows) for the missing-property print, and drop the sleh.c patch for now."""
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzzz-missing-property-name.patch'
LIST = REPO / 'patches/t733-xnu/early-entry.list'
SLEH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzz-early-panic-text.patch'

text = io.open(PATCH, encoding='utf-8').read()
text = text.replace('arm_early_stage(37, 0x00c00000, "missing property:")',
                    'arm_early_stage(36, 0x00c00000, "missing property:")')
text = text.replace('arm_early_stage(38, 0x00c00000, propertyName)',
                    'arm_early_stage(36, 0x00c00000, propertyName)')
io.open(PATCH, 'w', encoding='utf-8').write(text)
print('property patch now prints on stage 36')

if SLEH.is_file():
    SLEH.unlink()
    print('sleh.c patch removed from the series directory')

entries = [line for line in io.open(LIST, encoding='utf-8').read().splitlines()
           if line and 'early-panic-text' not in line]
LIST.write_text('\n'.join(entries) + '\n')
print('list tail:', entries[-2:])
