#!/usr/bin/env python3
"""Add the missing arm_early_stage declaration to the property-name patch."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
FEED = pathlib.Path('/root/UniXNU/out/feeds/xnu-b7545ced/osfmk/arm64/machine_routines.c')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzzz-missing-property-name.patch'

ANCHOR = '\t\tif (default_value == ML_READPROP_MANDATORY) {\n'
INSERT = [
    '\t\t\t/* UNIXNU_MISSING_PROPERTY: report the name before the panic; it always fits a line. */\n',
    '\t\t\textern void arm_early_stage(unsigned int stage, unsigned int color, const char *text);\n',
    '\t\t\tarm_early_stage(37, 0x00c00000, "missing property:");\n',
    '\t\t\tarm_early_stage(38, 0x00c00000, propertyName);\n',
]

original = io.open(FEED, encoding='utf-8').read().splitlines(keepends=True)
position = original.index(ANCHOR)
modified = original[:position] + INSERT + original[position:]

diff = list(difflib.unified_diff(original, modified,
                                 fromfile='a/osfmk/arm64/machine_routines.c',
                                 tofile='b/osfmk/arm64/machine_routines.c',
                                 n=5))
PATCH.write_text(''.join(diff))
print(''.join(diff[2:]))
