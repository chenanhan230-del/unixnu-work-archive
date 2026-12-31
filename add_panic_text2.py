#!/usr/bin/env python3
"""Early-panic message printer on stage 36 (the stage the console shows), split so nothing is cut off."""
import difflib
import io
import pathlib

REPO = pathlib.Path('/root/UniXNU-redwood')
SOURCE = pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/arm64/sleh.c')
PATCH = REPO / 'patches/t733-xnu/early-entry/zzzzzzzzzzz-early-panic-text.patch'
LIST = REPO / 'patches/t733-xnu/early-entry.list'

ANCHOR = '\tos_atomic_cmpxchg(&original_faulting_state, NULL, state, seq_cst);\n'
END_MARK = '\t// rdar://80659177\n'

INSERT = [
    '\t/* UNIXNU_EARLY_PANIC_TEXT: no current thread (TPIDR_EL1 == 0) means the ordinary panic path faults\n',
    '\t * in current_thread() before printing, so the message goes to the early console instead, split into\n',
    '\t * 40-character pieces so a long one is not cut off by the screen. */\n',
    '\tif (current_thread_fast() == NULL) {\n',
    '\t\tconst char *piece = msg;\n',
    '\t\tchar line[41];\n',
    '\t\tfor (;;) {\n',
    '\t\t\tunsigned int n = 0;\n',
    '\t\t\twhile (n < 40 && piece[n] != \'\\0\') {\n',
    '\t\t\t\tline[n] = piece[n];\n',
    '\t\t\t\tn++;\n',
    '\t\t\t}\n',
    '\t\t\tline[n] = \'\\0\';\n',
    '\t\t\tarm_early_stage(36, 0x00c00000, line);\n',
    '\t\t\tif (piece[n] == \'\\0\') {\n',
    '\t\t\t\tbreak;\n',
    '\t\t\t}\n',
    '\t\t\tpiece += n;\n',
    '\t\t}\n',
    '\t\tfor (;;) {\n',
    '\t\t\t__asm__ volatile ("wfe");\n',
    '\t\t}\n',
    '\t}\n',
]

lines = io.open(SOURCE, encoding='utf-8').read().splitlines(keepends=True)
anchor = lines.index(ANCHOR)
end = next(i for i in range(anchor + 1, len(lines)) if lines[i] == END_MARK)

before = lines[:anchor + 1] + lines[end:]
after = lines[:anchor + 1] + INSERT + lines[end:]

diff = list(difflib.unified_diff(before, after,
                                 fromfile='a/osfmk/arm64/sleh.c',
                                 tofile='b/osfmk/arm64/sleh.c',
                                 n=4))
PATCH.write_text(''.join(diff))

entries = [line for line in io.open(LIST, encoding='utf-8').read().splitlines()
           if line and 'early-panic-text' not in line and 'missing-property-name' not in line]
entries.append('early-entry/zzzzzzzzzzz-early-panic-text.patch')
entries.sort()
LIST.write_text('\n'.join(entries) + '\n')
print('patch lines:', len(diff))
print('list tail:', entries[-2:])
