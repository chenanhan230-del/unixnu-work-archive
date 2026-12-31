#!/usr/bin/env python3
"""Write the early-panic-text patch against the fully patched tree, and list it last in early-entry.list."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
SOURCE = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/arm64/sleh.c')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzz-early-panic-text.patch'
LIST = REPO / 'patches/t733-xnu/early-entry.list'

ANCHOR = '\tos_atomic_cmpxchg(&original_faulting_state, NULL, state, seq_cst);\n'
INSERT = [
    '\t/*\n',
    '\t * UNIXNU_EARLY_PANIC_TEXT: with no current thread (TPIDR_EL1 == 0) the ordinary panic path faults\n',
    '\t * inside current_thread() and the message never appears, so print it on the early console and stop.\n',
    '\t */\n',
    '\tif (current_thread_fast() == NULL) {\n',
    '\t\tarm_early_stage(36, 0x00c00000, msg);\n',
    '\t\tfor (;;) {\n',
    '\t\t\t__asm__ volatile ("wfe");\n',
    '\t\t}\n',
    '\t}\n',
]

original = io.open(SOURCE, encoding='utf-8').read().splitlines(keepends=True)
if ANCHOR not in original:
    raise SystemExit('anchor missing in the patched sleh.c')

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
print(''.join(diff))

entry = 'early-entry/zzzzzzzzzzz-early-panic-text.patch'
lines = [line for line in io.open(LIST, encoding='utf-8').read().splitlines() if line and entry not in line]
lines.append(entry)
lines.sort()
LIST.write_text('\n'.join(lines) + '\n')
print('early-entry.list tail:', lines[-2:])
