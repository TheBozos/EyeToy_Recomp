"""eyetoy_prepare.py <SCUS_973.19> <out.elf>: the executable as bozo-recomp should read it.

SCUS_973.19 is a Metrowerks CodeWarrior link with all its symbols, but its program sits in a single section, `main`
(0x100000-0x3ba180, flags WAX), holding the code, the VU microcode and the data together. bozo-recomp translates what an
executable section covers, so the data would be read as code (the first trial: 833 unknown words, 576 "functions" in
the data at odd addresses). The linker's own section symbols (STT_SECTION: .text, .vutext, .data, .rodata) give the real
layout:

  0x100000-0x326880  .text     the EE code (the last .text piece, setalpha_asm, ends at 0x326848; padding to .vutext)
  0x326880-0x32d650  .vutext   VU microcode (bozo-recomp leaves VU sections out)
  0x32d650-0x37d300  .data     .data, .vudata and .rodata
  0x37d300-0x3b57d0  .text     the static constructors (__sinit_*.cpp) up to __static_init, the table that lists them
  0x3b57d0-0x3ba180  .data     __static_init and the rest

The section `main` is replaced by those five (same file bytes, the program header and the load image unchanged), so
this file loads exactly as the disc's does. docs/RECOMP_NOTES.md has the evidence.
"""
import hashlib
import struct
import sys
from pathlib import Path

ELF_SHA1 = 'aeba6ae74e01512616f09358543472887563c6e9'  # SCUS_973.19, NTSC-U 1.00
MAIN = (0x100000, 0x3ba180)
SHF_WRITE, SHF_ALLOC, SHF_EXEC = 1, 2, 4
PIECES = [  # (name, start, end, flags)
    ('.text', 0x100000, 0x326880, SHF_ALLOC | SHF_EXEC),
    ('.vutext', 0x326880, 0x32d650, SHF_ALLOC | SHF_EXEC),
    ('.data', 0x32d650, 0x37d300, SHF_ALLOC | SHF_WRITE),
    ('.text', 0x37d300, 0x3b57d0, SHF_ALLOC | SHF_EXEC),
    ('.data', 0x3b57d0, 0x3ba180, SHF_ALLOC | SHF_WRITE),
]
SH = struct.Struct('<10I')  # name, type, flags, addr, offset, size, link, info, addralign, entsize


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    elf = bytearray(Path(sys.argv[1]).read_bytes())
    if hashlib.sha1(elf).hexdigest() != ELF_SHA1:
        print('SCUS_973.19: not the NTSC-U EyeToy: Play executable this port is built against', file=sys.stderr)
        return 1
    shoff = struct.unpack_from('<I', elf, 0x20)[0]
    shnum, shstrndx = struct.unpack_from('<HH', elf, 0x30)
    table = [list(SH.unpack_from(elf, shoff + i * 40)) for i in range(shnum)]
    strtab = table[shstrndx]
    names = bytearray(elf[strtab[4]:strtab[4] + strtab[5]])

    def name_of(sec):
        return names[sec[0]:names.index(0, sec[0])].decode()

    index = next(i for i, s in enumerate(table) if name_of(s) == 'main')
    main_sec = table[index]
    if (main_sec[3], main_sec[3] + main_sec[5]) != MAIN:
        print(f'section main at {main_sec[3]:#x}+{main_sec[5]:#x}, expected {MAIN[0]:#x}-{MAIN[1]:#x}', file=sys.stderr)
        return 1

    # The new names go at the end of the section-name table, which moves to the end of the file with it.
    name_offsets = {}
    for piece_name in {p[0] for p in PIECES}:
        name_offsets[piece_name] = len(names)
        names += piece_name.encode() + b'\0'

    pieces = []
    for piece_name, start, end, flags in PIECES:
        sec = list(main_sec)
        sec[0], sec[2] = name_offsets[piece_name], flags
        sec[3], sec[4], sec[5] = start, main_sec[4] + start - main_sec[3], end - start
        sec[8] = 16
        pieces.append(sec)
    # The first piece takes main's index (the symbols and .relmain name that index); the others are appended.
    table[index] = pieces[0]
    table += pieces[1:]

    del elf[shoff:]
    elf += bytes((-len(elf)) % 16)
    strtab[4], strtab[5] = len(elf), len(names)
    elf += names
    elf += bytes((-len(elf)) % 4)
    struct.pack_into('<I', elf, 0x20, len(elf))
    struct.pack_into('<H', elf, 0x30, len(table))
    elf += b''.join(SH.pack(*s) for s in table)
    out = Path(sys.argv[2])
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(elf)
    return 0


if __name__ == '__main__':
    sys.exit(main())
