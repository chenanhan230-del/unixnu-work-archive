#!/usr/bin/env python3
"""Widen the entry-sequence search window (0x1000 -> 0x8000) in both copies of the patch script."""
import pathlib

TARGETS = [
    pathlib.Path('/root/UniXNU-redwood/scripts/patch-xnu-entry-probe.py'),
    pathlib.Path('/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/scripts/patch-xnu-entry-probe.py'),
]

OLD = 'for va in range(START_FIRST_CPU, START_FIRST_CPU + 0x1000, 4):'
NEW = 'for va in range(START_FIRST_CPU, START_FIRST_CPU + 0x8000, 4):'

for path in TARGETS:
    if not path.is_file():
        print('missing', path)
        continue
    text = path.read_text()
    if NEW in text:
        print('already widened:', path)
        continue
    if OLD not in text:
        print('anchor missing:', path)
        continue
    path.write_text(text.replace(OLD, NEW, 1))
    print('widened:', path)
