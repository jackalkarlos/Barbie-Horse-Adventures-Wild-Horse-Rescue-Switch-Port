#!/usr/bin/env python3
"""Specialize the WHR terrain projection after VU translation."""
import hashlib
from pathlib import Path
import sys

KEY = "30D42FC54827A5A0"
DIGEST = "9dbc52caecf9215ad8d059d966f3267dd74241ebd13275897189381d481cc16e"
MARKER = "// WHR terrain projection"

# Project the interior vertices as a stream. The first two and the last
# iteration stay in the generator, including all architectural exit state.
PROJECT = r'''    // WHR terrain projection, VU pairs 0xEA0..0xF10.
#if defined(__aarch64__) || defined(__AVX2__)
    if constexpr (!kSticky) {
        const unsigned qwords = static_cast<std::uint16_t>(i2 - i1);
        const unsigned count = qwords / 4u;
        // No callback, delayed GIF read, sticky flag, or stop poll may be
        // skipped. Use the full generated loop for all exceptional cases.
        if (!packet.active() && fl.q_pending && !(qwords & 3u) && count > 1 &&
            count <= 256u - (steps & 255u)) {
            const v4u w = {0u, 0u, 0u, ~0u};
            const v4u xy = {~0u, ~0u, 0u, 0u};
            const v4u translation = vmuld(n31, vopaque(vsplat(0x3f800000u)));
            const v4u alpha = vsplat(n1[3]);
            const v4u fog_bias = vmuld(n3, vopaque(v4u{0u, 0u, 0u, 0x3f800000u}));
            const v4u scale = vload(r.vf[2]);
            v4u pos = n5, fog = n8, rgba = vload(r.vf[7]);
            for (unsigned left = count - 1; left; --left) {
                const v4u p = vopaque(vclamp(vload_ptr(qword(mem, i1 + 2u))));
                const v4u color = vopaque(vclamp(vload_ptr(qword(mem, i1 + 1u))));
                const v4u uv = vopaque(vclamp(vsel(scale, vload_ptr(qword(mem, i1 - 4u)), xy)));
                const v4u q = nqp;
                auto next = vmaddd(translation, n28, vsplat(p[0]));
                next = vmaddd(next, n29, vsplat(p[1]));
                next = vmaddd(next, n30, vsplat(p[2]));
                const auto stq = vmuld(uv, q);
                const auto xyz = vftoi_clean(vmuld(pos, q), 4);
                const auto f = vftoi_clean(fog, 4);
                // This iteration's Q is consumed by the next one. vdivz
                // preserves the VU divide exceptions, including signed zero.
                vdivz(r, 0x3F800000u, next[3], nqp, vsplat(next[3]));
                std::memcpy(qword(mem, i1 - 3u), &rgba, 16);
                std::memcpy(qword(mem, i1 - 10u) + 12, reinterpret_cast<const char *>(&f) + 12, 4);
                std::memcpy(qword(mem, i1 - 1u), &xyz, 12);
                std::memcpy(qword(mem, i1 - 4u), &stq, 12);
                rgba = vftoi_clean(vsel(color, vmuld(color, alpha), w), 0);
                fog = vopaque(vclamp(vmax(vmin(pos, vsplat(r.i)), vsplat(0u))));
                pos = vsel(next, vmaddd(fog_bias, n4, q), w);
                set_vi(i1, i1 + 4u);
            }
            // The last generated iteration restores the full register set.
            // Only W of VF8 survives, XYZ still contain the original bits.
            n5 = pos;
            n8 = vsel(n8, fog, w);
            vstore(r.vf[5], pos);
            vstore(r.vf[7], rgba);
            fl.q_value = r.q;
            fl.t += 15u * (count - 1u);
            fl.q_ready = fl.t + 4u;
            steps += count - 1u;
            st = 1;
        }
    }
#endif
'''


def section(text):
    start = text.index(f"template <bool kSticky>\nPS2_VU_BODY void vu1_{KEY}_b")
    end = text.index("\ntemplate <bool kSticky>", start + 30)
    return text[start:end]


def specialize(text):
    body = section(text)
    if MARKER in body:
        return text
    if hashlib.sha256(body.encode()).hexdigest() != DIGEST:
        raise ValueError("Unexpected WHR terrain schedule. Recheck the projection before building.")
    new = body.replace("L_0EA0: {", PROJECT + "L_0EA0: {")
    return text.replace(body, new)


if __name__ == "__main__":
    for folder in sys.argv[1:]:
        path, = (p for p in Path(folder).glob("*vu1_*.cpp")
                 if f"void vu1_{KEY}_b(" in p.read_text())
        old = path.read_text()
        new = specialize(old)
        if new != old:
            path.write_text(new)
        print(f"WHR terrain {KEY}: {path}")

