#!/usr/bin/env python3
"""Build all WHR static VU1 entries from SLUS_206.64. No trace input."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

from whr_vu_import import add, keys

ELF_SHA = '3d70a9bde2527c4c4eaed874d4261b29c29d4e644bff2e4fadcdbc3340607d5e'

def run(elf, dest, ensure):
    manifest = Path(__file__).with_name('whr_vu_static.keys')
    expected = set(manifest.read_text().splitlines())
    if len(expected) != 700 or 'E117E9CBE48BE337' not in expected:
        raise ValueError('invalid static manifest')
    table = dest/'vu1_table.cpp'
    original = keys(table.read_text())
    if ensure and expected <= original:
        print(f'WHR static VU1: {len(expected)} entries present, {len(original)} total')
        return
    if hashlib.sha256(elf.read_bytes()).hexdigest() != ELF_SHA:
        raise ValueError('unsupported SLUS_206.64 build')
    subprocess.run(['ninja','-C','build/tools','vurecomp'],check=True)
    compiler = Path('build/tools/vurecomp')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        scan, generic, whr = tmp/'scan', tmp/'generic', tmp/'whr'
        subprocess.run([compiler,'-',generic,'--elf',elf],check=True)
        stock = keys((generic/'vu1_table.cpp').read_text())
        # WHR-ARM already has the generic baseline in its generated units.
        if not stock <= original:
            raise ValueError('base WHR-ARM units are missing generic --elf entries')
        subprocess.run(['clang++-19','-std=c++20','-stdlib=libc++','-O2','-Iruntime/include',
                        'recomp/whr_vu_static.cpp','-o',scan],check=True)
        subprocess.run([scan,elf,whr],check=True,stdout=subprocess.DEVNULL)
        entries = {p.name[:16] for p in whr.glob('*.bin')}
        if stock | entries != expected:
            raise ValueError('static overlay inventory changed')
        add(whr,dest,compiler,roots_only=True)
    result = keys(table.read_text())
    if result != original | expected:
        raise ValueError('generated table coverage mismatch')
    print(f'Static WHR: {len(stock)} generic, {len(entries-stock)} additional, '
          f'{len(result-expected)} retained, {len(result)} total')

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--elf',type=Path,default=Path('games/WHR/disc/SLUS_206.64'))
    parser.add_argument('--dest',type=Path,default=Path('generated/WHR-ARM'))
    parser.add_argument('--ensure',action='store_true',help='skip scanning if all expected keys are registered')
    args = parser.parse_args()
    run(args.elf,args.dest,args.ensure)
