#!/usr/bin/env python3
"""DATA.WAD, EyeToy: Play's data pack (read by WADLINK.IRX, the wadlink0: device): list or extract it.

  python -I tools/eyetoy_wad.py game/DATA.WAD                     # the tree, with offsets and sizes
  python -I tools/eyetoy_wad.py game/DATA.WAD --extract <dir>     # every file (never commit the output)

Layout (little-endian), worked out from the file itself (docs/RECOMP_NOTES.md, "DATA.WAD"):
  0x0      u32 names_size; then names_size bytes: u16 (46), NUL-terminated names; a name offset counts from byte 4
  4+names  u32 dir_count; dir_count x {i32 name, child_count, first_child, next_sibling, file_count, first_file}
           (dir 0 is the root ".", -1 = none)
  then     u32 file_count; file_count x {u32 name, offset, size}
  data     the header rounded up to 2048 bytes; a file's offset counts from there (files start on 2048-byte sectors)
"""
import argparse, os, struct, sys

SECTOR = 2048


def read_wad(path):
    with open(path, 'rb') as f:
        names_size = struct.unpack('<I', f.read(4))[0]
        names = f.read(names_size)
        dir_count = struct.unpack('<I', f.read(4))[0]
        dirs = [struct.unpack('<6i', f.read(24)) for _ in range(dir_count)]
        file_count = struct.unpack('<I', f.read(4))[0]
        files = [struct.unpack('<3I', f.read(12)) for _ in range(file_count)]
        header_end = f.tell()
    base = (header_end + SECTOR - 1) // SECTOR * SECTOR

    def name(off):
        return names[off:names.index(b'\0', off)].decode('ascii')

    out = []  # (path, absolute offset, size)

    def walk(index, prefix):
        nm, child_count, first_child, _next, file_count_d, first_file = dirs[index]
        here = prefix if index == 0 else f'{prefix}{name(nm)}/'
        for k in range(file_count_d):
            fn, off, size = files[first_file + k]
            out.append((here + name(fn), base + off, size))
        child = first_child
        for _ in range(child_count):
            walk(child, here)
            child = dirs[child][3]
    walk(0, '')
    return base, dirs, files, out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('wad')
    ap.add_argument('--extract', metavar='DIR')
    a = ap.parse_args()
    base, dirs, files, entries = read_wad(a.wad)
    total = os.path.getsize(a.wad)
    bad = [e for e in entries if e[1] + e[2] > total]
    print(f'{len(dirs)} directories, {len(files)} files ({len(entries)} reached from the root), data at {base:#x}',
          file=sys.stderr)
    if bad:
        sys.exit(f'{len(bad)} files run past the end of the pack, e.g. {bad[0]}')
    if not a.extract:
        for p, off, size in entries:
            print(f'{off:#010x} {size:10d} {p}')
        return
    with open(a.wad, 'rb') as f:
        for p, off, size in entries:
            dest = os.path.join(a.extract, *p.split('/'))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            f.seek(off)
            with open(dest, 'wb') as o:
                o.write(f.read(size))


if __name__ == '__main__':
    main()
