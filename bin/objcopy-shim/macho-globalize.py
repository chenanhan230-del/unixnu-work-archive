#!/usr/bin/env python3
"""Mach-O object surgery for build-adreno6xx.py, without llvm-objcopy.

Why: build-adreno6xx.py defers two static-initializer objects with

    llvm-objcopy --remove-section=__DATA,__mod_init_func \
                 --globalize-symbol=__GLOBAL__sub_I_<file>  in.o out.o

The only objcopy here is Ubuntu's llvm-objcopy 18.1.8 ("compatible with GNU objcopy"), which cannot
read Mach-O at all:

    NativeAdrenoPublish.o: file not recognized: file format not recognized

and it also answers `option is not supported for MachO` for --globalize-symbol. An earlier check that
looked successful was a false positive: `echo rc=$?` reported the exit status of the pipeline's
trailing `head`.

Both edits are simple on an MH_OBJECT file, so this shim does them directly and never calls objcopy:

  * --remove-section=<SEG,SECT | SECT>: zero the section's size/offset/reloff/nreloc. The linker then
    sees an empty __mod_init_func and runs no initializer at load time; the bytes stay in the file.
  * --globalize-symbol=<NAME>: flip the nlist_64 entry to N_SECT|N_EXT so the driver can call it
    through its asm alias.

Only MH_OBJECT (relocatable) is handled; anything else is refused loudly instead of silently copied.
"""
import struct
import sys

MH_MAGIC_64 = 0xFEEDFACF
MH_OBJECT = 0x1
LC_SEGMENT_64 = 0x19
LC_SYMTAB = 0x2
N_TYPE_MASK = 0x0E
N_EXT = 0x01
N_SECT = 0x0E
SECTION_64_SIZE = 80
SEGMENT_64_SIZE = 72


def parse(path):
    data = bytearray(open(path, "rb").read())
    magic, cputype, _sub, filetype, ncmds, _sizeofcmds, _flags, _res = struct.unpack_from("<IiiIIIII", data, 0)
    if magic != MH_MAGIC_64:
        raise SystemExit("%s: not a 64-bit Mach-O (magic %#x)" % (path, magic))
    if filetype != MH_OBJECT:
        raise SystemExit("%s: not MH_OBJECT (filetype %d); refusing to guess" % (path, filetype))
    commands = []
    offset = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", data, offset)
        commands.append((cmd, offset, cmdsize))
        offset += cmdsize
    return data, commands


def zero_section(data, commands, wanted):
    segment_name, _, section_name = wanted.rpartition(",")
    for cmd, offset, cmdsize in commands:
        if cmd != LC_SEGMENT_64:
            continue
        segname = bytes(data[offset + 8:offset + 24]).split(b"\0", 1)[0].decode("ascii", "replace")
        nsects, = struct.unpack_from("<I", data, offset + 64)
        for index in range(nsects):
            base = offset + SEGMENT_64_SIZE + index * SECTION_64_SIZE
            sect = bytes(data[base:base + 16]).split(b"\0", 1)[0].decode("ascii", "replace")
            seg = bytes(data[base + 16:base + 32]).split(b"\0", 1)[0].decode("ascii", "replace")
            if sect != section_name:
                continue
            if segment_name and seg != segment_name and segname != segment_name:
                continue
            struct.pack_into("<Q", data, base + 40, 0)      # size
            struct.pack_into("<I", data, base + 48, 0)      # offset
            struct.pack_into("<I", data, base + 52, 0)      # align
            struct.pack_into("<I", data, base + 56, 0)      # reloff
            struct.pack_into("<I", data, base + 60, 0)      # nreloc
            return True
    return False


def globalize(data, commands, symbol):
    symtab = None
    for cmd, offset, _cmdsize in commands:
        if cmd == LC_SYMTAB:
            symtab = struct.unpack_from("<IIII", data, offset + 8)
            break
    if symtab is None:
        return False
    symoff, nsyms, stroff, strsize = symtab
    wanted = symbol.encode()
    for index in range(nsyms):
        base = symoff + 16 * index
        strx, ntype = struct.unpack_from("<IB", data, base)
        if strx >= strsize:
            continue
        end = data.find(b"\0", stroff + strx)
        if end < 0 or data[stroff + strx:end] != wanted:
            continue
        data[base + 4] = (ntype & ~N_TYPE_MASK) | N_SECT | N_EXT
        return True
    return False


def main():
    arguments = sys.argv[1:]
    remove = []
    globalize_symbols = []
    positional = []
    for argument in arguments:
        if argument.startswith("--remove-section="):
            remove.append(argument.split("=", 1)[1])
        elif argument.startswith("--globalize-symbol="):
            globalize_symbols.append(argument.split("=", 1)[1])
        elif argument.startswith("-"):
            raise SystemExit("macho-surgery: unsupported option %s" % argument)
        else:
            positional.append(argument)
    if len(positional) != 2:
        raise SystemExit("macho-surgery: expected INPUT OUTPUT, got %r" % (positional,))
    source, target = positional

    data, commands = parse(source)
    for wanted in remove:
        if not zero_section(data, commands, wanted):
            raise SystemExit("macho-surgery: section %s not found in %s" % (wanted, source))
        print("macho-surgery: %s emptied in %s" % (wanted, target.split("/")[-1]), file=sys.stderr)
    for symbol in globalize_symbols:
        if not globalize(data, commands, symbol):
            raise SystemExit("macho-surgery: symbol %s not found in %s" % (symbol, source))
        print("macho-surgery: %s -> external" % symbol, file=sys.stderr)
    open(target, "wb").write(data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
