#!/usr/bin/env python3
"""Report the missing device-tree property on the early console before the panic, and drop the sleh.c patch."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
FEED = pathlib.Path('/root/UniXNU/out/feeds/xnu-b7545ced/osfmk/arm64/machine_routines.c')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzzz-missing-property-name.patch'
LIST = REPO / 'patches/t733-xnu/early-entry.list'
OLD = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzz-early-panic-text.patch'

ANCHOR = '\t\tif (default_value == ML_READPROP_MANDATORY) {\n'
INSERT = [
    '\t\t\t/* UNIXNU_MISSING_PROPERTY: the name is short and always fits a line. */\n',
    '\t\t\tarm_early_stage(37, 0x00c00000, "missing property:");\n',
    '\t\t\tarm_early_stage(38, 0x00c00000, propertyName);\n',
]

original = io.open(FEED, encoding='utf-8').read().splitlines(keepends=True)
if ANCHOR not in original:
    raise SystemExit('anchor missing in machine_routines.c')
position = original.index(ANCHOR)
modified = original[:position] + INSERT + original[position:]

diff = list(difflib.unified_diff(original, modified,
                                 fromfile='a/osfmk/arm64/machine_routines.c',
                                 tofile='b/osfmk/arm64/machine_routines.c',
                                 n=5))
PATCH.write_text(''.join(diff))
print(''.join(diff[2:]))

if OLD.is_file():
    OLD.unlink()
lines = [line for line in io.open(LIST, encoding='utf-8').read().splitlines()
         if line and 'early-panic-text' not in line and 'missing-property-name' not in line]
lines.append('early-entry/zzzzzzzzzzzz-missing-property-name.patch')
lines.sort()
LIST.write_text('\n'.join(lines) + '\n')
print('list tail:', lines[-3:])
