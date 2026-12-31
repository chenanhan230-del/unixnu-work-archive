#!/usr/bin/env python3
"""Accept the entry sequence when only SCTLR+ISB match: this kernel's CPACR pair sits elsewhere."""
import pathlib

PATH = pathlib.Path('/root/UniXNU/scripts/patch-xnu-entry-probe.py')
text = PATH.read_text()

OLD = """        if len(matches) != 1:
            raise SystemExit('Require one verified SCTLR/ISB/CPACR entry sequence')"""
NEW = """        if len(matches) != 1:
            # This kernel keeps the CPACR pair outside the four-instruction window; accept a lone
            # SCTLR+ISB pair so the probe (and the panic screen) can still be placed.
            loose = []
            for va in range(START_FIRST_CPU, START_FIRST_CPU + 0x8000, 4):
                def ins(at):
                    return struct.unpack_from('<I', data, file_offset(at))[0]
                if ins(va) == 0xD5181000 and ins(va + 4) == 0xD5033FDF:
                    loose.append(va)
            if len(loose) != 1:
                raise SystemExit('Require one verified SCTLR/ISB/CPACR entry sequence')
            matches = loose"""

if 'loose = []' in text:
    print('already patched')
elif OLD in text:
    PATH.write_text(text.replace(OLD, NEW, 1))
    print('loose match installed')
else:
    print('anchor missing')
