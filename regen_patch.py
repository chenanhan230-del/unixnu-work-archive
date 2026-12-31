#!/usr/bin/env python3
"""Regenerate the early-panic patch as a valid unified diff (difflib, so the hunk counts are right)."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
SOURCE = pathlib.Path('/root/UniXNU/out/feeds/xnu-b7545ced/osfmk/arm64/sleh.c')
PATCH = REPO / 'patches/t733-xnu/zzzzzzzz-early-panic-text.patch'

original = io.open(SOURCE, encoding='utf-8').read().splitlines(keepends=True)

ANCHOR = '\tos_atomic_cmpxchg(&original_faulting_state, NULL, state, seq_cst);\n'
if ANCHOR not in original:
    raise SystemExit('anchor missing in sleh.c')

INSERT = [
    '\t/*\n',
    '\t * UNIXNU_EARLY_PANIC_TEXT: before any thread exists (TPIDR_EL1 == 0) the ordinary panic path\n',
    '\t * faults inside current_thread() and the message is never printed, so put it on the early\n',
    '\t * console and stop instead of looping through the fault.\n',
    '\t */\n',
    '\tif (current_thread_fast() == NULL) {\n',
    '\t\tarm_early_stage(36, 0x00c00000, msg);\n',
    '\t\tfor (;;) {\n',
    '\t\t\t__asm__ volatile ("wfe");\n',
    '\t\t}\n',
    '\t}\n',
]

modified = []
for line in original:
    modified.append(line)
    if line == ANCHOR:
        modified.extend(INSERT)

diff = list(difflib.unified_diff(original, modified,
                                 fromfile='a/osfmk/arm64/sleh.c',
                                 tofile='b/osfmk/arm64/sleh.c',
                                 n=4))
PATCH.write_text(''.join(diff))
print(''.join(diff[:10]))
print(f'patch lines: {len(diff)}')
