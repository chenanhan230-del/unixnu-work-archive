#!/usr/bin/env python3
"""Disable graphical (screen) text console painting so kprintf never holds
vcputc_lock for hundreds of ms. Serial debug output is unaffected.

Idempotent: python3 patch-serial-console.py [--check]
"""
import sys, pathlib

F = pathlib.Path("/root/UniXNU/out/redwood/ipados-17.7.11-21H461/redwood/tree/.cache/xnu-work/osfmk/console/video_console.c")

DECL = "static boolean_t native_vc_paint_enabled = FALSE;\n"
MARK = "native_vc_paint_enabled"

ANCHOR = """void
vcputc_options(char c, __unused bool poll)
{
\tif (boot_progress_active()) { boot_progress_putc(c); return; }
"""

NEW = """void
vcputc_options(char c, __unused bool poll)
{
\tif (boot_progress_active()) { boot_progress_putc(c); return; }
\tif (!native_vc_paint_enabled) {
\t\treturn;
\t}
"""

def main():
    check = "--check" in sys.argv
    src = F.read_text()
    if MARK in src:
        print("ok serial-console-only patch already applied")
        return 0
    if ANCHOR not in src:
        print("FAIL anchor not found in %s" % F)
        return 1
    if check:
        print("PEND serial-console-only patch not applied (anchor found)")
        return 0
    out = src.replace(ANCHOR, NEW, 1)
    # declare the flag just before the function definition
    out = out.replace("void\nvcputc_options(char c, __unused bool poll)", DECL + "\nvoid\nvcputc_options(char c, __unused bool poll)", 1)
    F.write_text(out)
    print("applied serial-console-only patch")
    return 0

sys.exit(main())
