#!/usr/bin/env python3
"""Build WHR block clusters from PS2_CAPTURE_MODULES and the matching Mode 2 disc."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import tempfile

NAMES = 'CDVDSTM SIO2MAN MTAPMAN PADMAN LIBSD SDRDRV MCMAN MCSERV BSTREAM MSTREAM'.split()

def u32(buf, pos):
    return struct.unpack_from('<I', buf, pos)[0]

def directory(sector, record):
    start = u32(record, 2)
    result = {}
    for i in range((u32(record, 10)+2047)//2048):
        data = sector(start+i)
        pos = 0
        while pos < len(data) and data[pos]:
            r = data[pos:pos+data[pos]]
            result[r[33:33+r[32]].decode('ascii').split(';')[0]] = r
            pos += len(r)
    return result

def metadata(disc):
    def sector(lba):
        disc.seek(2352*lba + 24)
        return disc.read(2048)
    root = sector(16)
    if root[1:6] != b'CD001':
        raise ValueError('expected a Mode 2 WHR disc.bin')
    modules = directory(sector, directory(sector, root[156:])['MODULES'])
    for name in NAMES:
        elf = sector(u32(modules[name+'.IRX'], 2))
        off = u32(elf, 28)
        step, count = struct.unpack_from('<HH', elf, 42)
        mod = next(u32(elf, h+4) for h in range(off, off+step*count, step) if u32(elf,h)==0x70000080)
        yield name, u32(elf,mod+4), u32(elf,mod+12)

def build(args):
    captures = {}
    for row in (args.capture/'manifest.txt').read_text().splitlines():
        kind, base, size, digest, path = row.split()
        m = re.search(r'_([A-Z0-9]+)\.IRX_1$', path.upper())
        if kind != 'iop' or not m:
            continue
        snap = args.capture / f'iop_{base}_{digest[:8]}.bin'
        data = snap.read_bytes()
        if hashlib.sha256(data).hexdigest() != digest or len(data) != int(size,16):
            raise ValueError(f'bad snapshot {snap}')
        captures[m[1]] = (snap, base)
    missing = set(NAMES) - captures.keys()
    if missing:
        raise ValueError('Missing IOP captures: ' + ', '.join(sorted(missing)))
    with args.disc.open('rb') as disc, tempfile.TemporaryDirectory(dir=args.dest) as tmp:
        entries = []
        for name, entry, size in metadata(disc):
            snap, base = captures[name]
            result = subprocess.check_output([args.tool, '--blocks', snap, base, f'{size:x}', f'{entry:x}',
                                              Path(tmp)/('aot_'+name)], text=True)
            prefix, parts, blocks = result.split()
            print(name, base, hex(size), blocks, 'blocks')
            entries.extend(f'register_{prefix}_{i}' for i in range(int(parts)))
        table = '#include "iop/aot.hpp"\n#include <cstdio>\n#include <cstdlib>\n'
        table += ''.join(f'void {fn}();\n' for fn in entries)
        table += '''void register_generated_ioprecomp() {
    if (const char *v = std::getenv("PS2_IOP_AOT"); v && *v == '0') return;
'''
        table += ''.join(f'    {fn}();\n' for fn in entries)
        table += '''    std::fprintf(stderr, "[iop-aot] WHR: 10 modules, %zu blocks registered\\n", ps2::iop::aot::entries.size());
}
'''
        (Path(tmp)/'aot_whr_table.cpp').write_text(table)
        for old in args.dest.glob('aot_*.cpp'):
            if old.name.split('_')[1] in NAMES and not (Path(tmp)/old.name).exists():
                old.unlink()
        for f in Path(tmp).glob('*.cpp'):
            dest = args.dest/f.name
            if not dest.exists() or f.read_bytes() != dest.read_bytes():
                f.replace(dest)

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    for arg in ('disc', 'capture', 'dest'):
        p.add_argument(arg,type=Path)
    p.add_argument('--tool', default='build/tools/ioprecomp')
    build(p.parse_args())
