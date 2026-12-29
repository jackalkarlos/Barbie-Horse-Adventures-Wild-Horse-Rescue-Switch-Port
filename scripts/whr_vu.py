#!/usr/bin/env python3
"""Specialize the E117 inner loop after vurecomp. Accept only the known schedule."""
from pathlib import Path
import sys
import re

def specialize(text):
    start = text.index('PS2_VU_BODY void vu1_E117E9CBE48BE337_b(')
    end = text.index('static __attribute__((noinline, cold))', start)
    body = text[start:end]
    if 'whr_column' in body:
        return text
    mul = 'vmuld(n31, vopaque(vsplat(0x3F800000u)))'
    if body.count(mul) != 5 or body.count('n31 =') != 1:
        raise ValueError('unexpected transform schedule')
    body = body.replace(mul, 'whr_column').replace('    goto L_00C0;',
        '    const v4u whr_column = ' + mul + ';\n    goto L_00C0;')
    a, b = body.index('L_0248:'), body.index('L_02B0:')
    loop = body[a:b]
    if loop.count('++fl.t') != 13 or loop.count('store_group') != 1 or loop.count('goto ') != 2:
        raise ValueError('unexpected loop layout')
    # Stage VF and ACC locally. No XGKICK inside this loop. The grouped store
    # still checks the previous packet and runs at the exact VU cycle.
    regs = sorted(set(re.findall(r'r\.(vf\[\d+\]|acc)',loop)))
    init, commit = '', ''
    for reg in regs:
        local = 'tmp_' + reg.replace('[','').replace(']','')
        init += f'        auto {local} = r.{reg};\n'
        commit += f'        r.{reg} = {local};\n'
        loop = loop.replace('r.'+reg,local)
    loop = loop.replace('goto give_up;', 'goto whr_stop;')
    loop = loop.replace('store_group<-14, 0, 5u>(mem, packet, fl.t, &daz, run, i1 + 0u)',
                        'packet.active() ? store_group<-14, 0, 5u>(mem, packet, fl.t, &daz, run, i1) : qword(mem, i1)')
    loop = '    {\n' + init + loop + commit + '        goto L_02B0;\nwhr_stop:\n' + commit + '        goto give_up;\n    }\n'
    body = body[:a] + loop + body[b:]
    return text[:start] + body + text[end:]

if __name__ == '__main__':
    for folder in sys.argv[1:]:
        path, = [p for p in Path(folder).glob('*vu1_*.cpp') if 'void vu1_E117E9CBE48BE337_b(' in p.read_text()]
        original = path.read_text()
        changed = specialize(original)
        if changed != original:
            path.write_text(changed)
