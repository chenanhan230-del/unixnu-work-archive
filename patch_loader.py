#!/usr/bin/env python3
"""Relax XNULOADER's kernel layout check so a UniXNU kernel with prelink segments is accepted.

The loader required the kernel's lowest segment to sit at or above KERNEL_VIRT_BASE + KERNEL_LINK_OFFSET
(0xfffffff007000000). UniXNU's kernel also carries __PRELINK_TEXT / __PLK_TEXT_EXEC below that, still
inside the same 6 GiB virtual window, so accept anything at or above KERNEL_VIRT_BASE.
"""
import io
import pathlib

PATH = pathlib.Path('/mnt/d/SteamLibrary/工作区/redwood-ios/01-hakios/hakios/xnuloader/loader.c')
OLD = """	if (vm_lo < KERNEL_VIRT_BASE + KERNEL_LINK_OFFSET || entry_va == 0 || vm_hi < vm_lo ||
	    vm_hi - KERNEL_VIRT_BASE > MAX_MEM_SIZE) {"""
NEW = """	/* UNIXNU_PRELINK_SEGMENTS: a UniXNU kernel also maps __PRELINK_TEXT below the link offset. */
	if (vm_lo < KERNEL_VIRT_BASE || entry_va == 0 || vm_hi < vm_lo ||
	    vm_hi - KERNEL_VIRT_BASE > MAX_MEM_SIZE) {"""

source = io.open(PATH, encoding='utf-8').read()
if 'UNIXNU_PRELINK_SEGMENTS' in source:
    print('already patched')
elif OLD in source:
    io.open(PATH, 'w', encoding='utf-8').write(source.replace(OLD, NEW, 1))
    print('loader.c: layout check accepts prelink segments')
else:
    print('anchor missing')
