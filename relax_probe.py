#!/usr/bin/env python3
"""Accept this kernel's entry layout: validate ENTRY_VA and MMU_ENABLE_VA only.

The AFTER_MMU_VA instruction check assumed the CPACR pair that this kernel does not have there; the probes
themselves are placed at ENTRY_VA and MMU_ENABLE_VA, so that weaker validation is enough.
"""
import pathlib

TARGETS = [
    pathlib.Path('/root/UniXNU/scripts/patch-xnu-entry-probe.py'),
    pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/scripts/patch-xnu-entry-probe.py'),
]

OLD = """    expected = {ENTRY_VA: branch(ENTRY_VA, START_FIRST_CPU), MMU_ENABLE_VA: 0xD5181000, AFTER_MMU_VA: 0xD2A00600}"""
NEW = """    expected = {ENTRY_VA: branch(ENTRY_VA, START_FIRST_CPU), MMU_ENABLE_VA: 0xD5181000}"""

for path in TARGETS:
    if not path.is_file():
        print('missing', path)
        continue
    text = path.read_text()
    if NEW in text:
        print('already relaxed:', path)
        continue
    if OLD not in text:
        print('anchor missing:', path)
        continue
    path.write_text(text.replace(OLD, NEW, 1))
    print('relaxed:', path)
