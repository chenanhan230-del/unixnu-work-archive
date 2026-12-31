#!/usr/bin/env python3
"""Generate bring-up stubs for the symbols a kernel link still misses."""
import argparse
import pathlib
import re

TEMPLATE = """\
/* generated bring-up stubs: one empty definition per unresolved kernel symbol */
#include <stdint.h>
#include <stddef.h>
{declarations}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--symbols', type=pathlib.Path, required=True)
    parser.add_argument('--output', type=pathlib.Path, required=True)
    args = parser.parse_args()

    names, seen = [], set()
    for line in args.symbols.read_text().splitlines():
        name = line.strip().strip('"').replace(', referenced', '')
        if not name or name in seen:
            continue
        if not re.fullmatch(r'[A-Za-z0-9_$.]+', name):
            continue
        seen.add(name)
        names.append(name)

    declarations = []
    for index, name in enumerate(names):
        declarations.append(
            f'uint64_t stub_{index}(void) __asm__("{name}");\n'
            f'uint64_t stub_{index}(void) {{ return 0; }}\n')

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(TEMPLATE.format(declarations='\n'.join(declarations)))
    print(f'{len(names)} stubs -> {args.output}')


if __name__ == '__main__':
    main()
