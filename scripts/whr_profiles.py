#!/usr/bin/env python3
"""Stage WHR training data. Reject different builds and incomplete console writes."""
import argparse
from pathlib import Path
import re
import struct
import tempfile

def check_gcda(buf, note):
    # Little-endian GCC 15 GCDA and GCNO share version and compilation stamp.
    if len(buf) < 32 or buf[:4] != b'adcg' or note[:4] != b'oncg' or buf[4:12] != note[4:12]:
        raise ValueError('bad GCDA or wrong training binary')
    pos = 16
    counters = False
    while pos+4 <= len(buf):
        tag, = struct.unpack_from('<I',buf,pos)
        if not tag:
            if not counters:
                raise ValueError('no counter records')
            return
        if pos+8 > len(buf):
            break
        length, = struct.unpack_from('<i',buf,pos+4)
        if tag == 0x01a10000 and length != 0:
            counters = True
        pos += 8+max(length,0)
    raise ValueError('incomplete GCDA')

def stage(folder, train, out):
    prefix = train.resolve().as_posix()+'/'
    found = {}
    for line in (folder/'index.txt').read_text().splitlines():
        n, path = line.strip().split(' ',1)
        if not re.fullmatch(r'\d{4}', n) or not path.startswith(prefix):
            raise ValueError('index does not match the training build')
        rel = path[len(prefix):]
        if not re.fullmatch(r'CMakeFiles/[A-Za-z0-9_./+-]+\.gcda', rel) or '..' in rel:
            raise ValueError('unexpected profile name')
        if found.setdefault(n, rel) != rel:
            raise ValueError('different recording runs mixed')
    if not found:
        raise ValueError('no profile entries')
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        files = set()
        units = 0
        for n, rel in found.items():
            data = (folder/(n+'.gcda')).read_bytes()
            note = (train/rel).with_suffix('.gcno')
            try:
                check_gcda(data, note.read_bytes()[:12])
            except ValueError as e:
                raise ValueError(f'{n}.gcda ({rel}): {e}') from e
            name = rel.replace('/','#')
            (Path(tmp)/name).write_bytes(data)
            files.add(name)
            units += '/generated/WHR-ARM/unit_' in rel
        if not units:
            raise ValueError('no WHR EE unit recorded')
        out.mkdir(exist_ok=True)
        for prev in out.glob('CMakeFiles#*.gcda'):
            if prev.name not in files:
                prev.unlink()
        for path in Path(tmp).iterdir():
            path.replace(out/path.name)
        print(f'{len(files)} verified profiles, {units} EE units')

if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('folder',type=Path)
    p.add_argument('--train',type=Path,default=Path('build/whr-train'))
    p.add_argument('--out',type=Path,default=Path('build/whr-profiles'))
    args = p.parse_args()
    stage(args.folder,args.train,args.out)
