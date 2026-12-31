#!/usr/bin/env python3
"""Make the early-panic print split long messages so the screen shows the whole string."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
SOURCE = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/arm64/sleh.c')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzz-early-panic-text.patch'

ANCHOR = '\tos_atomic_cmpxchg(&original_faulting_state, NULL, state, seq_cst);\n'
MARKER = 'UNIXNU_EARLY_PANIC_TEXT'

original = io.open(SOURCE, encoding='utf-8').read().splitlines(keepends=True)

# drop whatever the previous version of this patch inserted
cleaned, skipping = [], False
for line in original:
    if MARKER in line:
        skipping, _ = True, None
        cleaned.append('\t/* UNIXNU_EARLY_PANIC_TEXT_BLOCK */\n')
        continue
    if skipping:
        if line == '\t}\n':
            skipping = False
        continue
    cleaned.append(line)
original = cleaned

INSERT = [
    '\t/* UNIXNU_EARLY_PANIC_TEXT: with no current thread (TPIDR_EL1 == 0) the ordinary panic path faults\n',
    '\t * inside current_thread() and the message never appears, so print it on the early console and stop.\n',
    '\t * Long messages are split so the whole string reaches a 80-column screen. */\n',
    '\tif (current_thread_fast() == NULL) {\n',
    '\t\tconst char *text = msg;\n',
    '\t\tchar chunk[41];\n',
    '\t\tfor (;;) {\n',
    '\t\t\tunsigned int take = 0;\n',
    '\t\t\twhile (take < 40 && text[take] != \'\\0\') {\n',
    '\t\t\t\tchunk[take] = text[take];\n',
    '\t\t\t\ttake++;\n',
    '\t\t\t}\n',
    '\t\t\tchunk[take] = \'\\0\';\n',
    '\t\t\tarm_early_stage(36, 0x00c00000, chunk);\n',
    '\t\t\tif (text[take] == \'\\0\') {\n',
    '\t\t\t\tbreak;\n',
    '\t\t\t}\n',
    '\t\t\ttext += take;\n',
    '\t\t}\n',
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
print(''.join(diff[2:]))
print(f'patch lines: {len(diff)}')
