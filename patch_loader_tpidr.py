#!/usr/bin/env python3
"""Point TPIDR_EL1 at mapped kernel data before the jump, so XNU's panic path can run.

XNULOADER enters the kernel with TPIDR_EL1 == 0, so current_thread() is NULL and any panic that wants the
thread state faults at 0x1d0 instead of printing. A diagnostic only: the value is inside the kernel's
__DATA so the read succeeds, which lets the panic message through.
"""
import io
import pathlib

PATH = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnuloader/loader.c')
OLD = """                "mov x0, %1\\n"
                "br %0\\n"
                : : "r" (entry), "r" (boot_args_pa) : "x0", "x2", "x3");"""
NEW = """                "mov x0, %1\\n"
                /* UNIXNU_TPIDR_PROBE: TPIDR_EL1 is the thread register; a NULL current_thread() makes the
                 * panic path fault at 0x1d0 before it can print. Point it at mapped kernel data. */
                "mov x4, #0x0000\\n"
                "movk x4, #0x8000, lsl #16\\n"
                "movk x4, #0xffff, lsl #32\\n"
                "movk x4, #0xffff, lsl #48\\n"
                "msr tpidr_el1, x4\\n"
                "msr tpidr_el0, xzr\\n"
                "br %0\\n"
                : : "r" (entry), "r" (boot_args_pa) : "x0", "x2", "x3", "x4");"""

source = io.open(PATH, encoding='utf-8').read()
if 'UNIXNU_TPIDR_PROBE' in source:
    print('already patched')
elif OLD in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('loader.c: TPIDR_EL1 seeded with mapped kernel data before the jump')
else:
    print('anchor missing')
