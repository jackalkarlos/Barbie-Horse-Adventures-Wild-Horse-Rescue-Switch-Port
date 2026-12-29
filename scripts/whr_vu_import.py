#!/usr/bin/env python3
"""Append previously unseen VU1 roots and jump targets. Preserve the existing 457 programs."""
import argparse
import hashlib
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

def keys(text):
    return set(re.findall(r'\{0x([A-F0-9]{16})ull, vu1_\1, 1\}', text))

def add(record, dest, compiler, roots_only=False):
    index = dest/'vu1_table.cpp'
    original = index.read_text()
    known = keys(original)
    # The static scanner validates the generic ELF set before calling add().
    # On a fresh build the E117 program is part of the incoming set.
    if not roots_only and (len(known) < 457 or 'E117E9CBE48BE337' not in known):
        raise ValueError('expected WHR-ARM table')
    with tempfile.TemporaryDirectory() as tmp:
        incoming, emitted = Path(tmp)/'incoming', Path(tmp)/'emitted'
        incoming.mkdir()
        for f in sorted(record.glob('*.bin')):
            m = re.fullmatch(r'([0-9A-F]{16})_([0-9A-F]{4})\.bin', f.name)
            if not m or f.stat().st_size != 16384 or int(m[2],16) >= 16384 or int(m[2],16)%8:
                raise ValueError(f'bad VU1 recording: {f}')
            if m[1] not in known:
                shutil.copyfile(f,incoming/f.name)
        if not any(incoming.iterdir()):
            print(f'No new VU1 recordings ({len(known)} compiled)')
            return
        if roots_only:
            # Stable generator order independent of directory timestamps.
            import os
            for i, f in enumerate(sorted(incoming.iterdir())):
                os.utime(f, (1500000000+i,1500000000+i))
        subprocess.run([compiler,incoming,emitted]+(['--roots-only'] if roots_only else []),check=True)
        extra = keys((emitted/'vu1_table.cpp').read_text()) - known
        if roots_only and extra != {f.stem[:16] for f in incoming.iterdir()}:
            raise ValueError('not all static candidates were compiled')
        if not extra:
            raise ValueError('recordings did not yield additional compilable programs')
        group = 'more_' + hashlib.sha256(''.join(sorted(extra)).encode()).hexdigest()[:16]
        # Separate namespaces allow a captured jump target already in the game
        # to appear in an extra source file without a duplicate symbol.
        for f in emitted.glob('vu1_[0-9]*.cpp'):
            text = f.read_text().replace('namespace gen {', f'namespace gen::{group} {{')
            (dest/(group+'_'+f.name)).write_text(text)
        decl = ''.join(f'void vu1_{k}(ps2::Vu0Regs &, std::uint8_t *);\n' for k in sorted(extra))
        names = ''.join(f'using {group}::vu1_{k};\n' for k in sorted(extra))
        body = ''.join(f'    {{0x{k}ull, vu1_{k}, 1}},\n' for k in sorted(extra))
        changed = original.replace('namespace gen {', 'namespace gen {\nnamespace '+group+' {\n'+decl+'}\n'+names,1)
        changed = changed.replace('const ps2::vu::Program kVuPrograms[] = {\n', 'const ps2::vu::Program kVuPrograms[] = {\n'+body)
        changed = changed.replace(f'gen::kVuPrograms, {len(known)}u',f'gen::kVuPrograms, {len(known|extra)}u')
        if keys(changed) != known|extra or f'gen::kVuPrograms, {len(known|extra)}u' not in changed:
            raise ValueError('unexpected table layout')
        index.write_text(changed)
        print(f'Added {len(extra)} VU1 programs, total {len(known|extra)}')

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('record',type=Path)
    p.add_argument('--dest',type=Path,default=Path('generated/WHR-ARM'))
    p.add_argument('--compiler',default='build/tools/vurecomp')
    a = p.parse_args()
    add(a.record,a.dest,a.compiler)
