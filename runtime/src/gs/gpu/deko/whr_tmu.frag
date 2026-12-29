#version 450
// hw_vs outputs. The CPU only binds decoded, full-size RGBA8 images,
// with the GS wrap modes mapped to the sampler. Region modes use hw_fs.
layout(binding=0) uniform sampler2D picture;
layout(binding=1) uniform sampler2D picture1;
layout(binding=2) uniform sampler2D picture2;
layout(binding=3) uniform sampler2D picture3;
layout(location=0) in vec4 color;
layout(location=1) in vec4 stqf;
layout(location=2) flat in uvec4 t0;
layout(location=4) flat in uvec4 t2;
layout(location=0, index=0) out vec4 result;
layout(location=0, index=1) out vec4 factor;

void main() {
    uint flags = t0.x, modes = t0.y;
    vec2 extent = vec2(1u << (t0.w & 255u), 1u << (t0.w >> 8u));
    vec2 uv = (flags & 16u) != 0u ? stqf.xy / (16.0 * extent) :
              stqf.xy / (stqf.z == 0.0 ? 1.0 : stqf.z);
    // hw_vs passes setup word 7 unchanged. Bits 30-31 select a texture
    // within this draw. Keep static bindings for Maxwell.
    vec4 pixel;
    switch (modes >> 30u) {
        case 1u: pixel = textureLod(picture1, uv, 0.0); break;
        case 2u: pixel = textureLod(picture2, uv, 0.0); break;
        case 3u: pixel = textureLod(picture3, uv, 0.0); break;
        default: pixel = textureLod(picture, uv, 0.0); break;
    }
    ivec4 x = ivec4(pixel * 255.0 + 0.5);
    ivec4 c = ivec4(color);
    uint tfx = (modes >> 20u) & 3u;
    if (tfx == 1u) c.rgb = x.rgb;
    else c.rgb = clamp(((x.rgb * c.rgb) >> 7) + (tfx >= 2u ? c.a : 0), 0, 255);
    if ((flags & 8192u) != 0u) {
        c.a = tfx == 0u ? clamp((x.a * c.a) >> 7, 0, 255) :
              tfx == 2u ? clamp(x.a + c.a, 0, 255) : x.a;
    }
    if ((flags & 4u) != 0u) {
        int f = int(stqf.w);
        ivec3 fog = ivec3(t2.x, t2.x >> 8, t2.x >> 16) & 255;
        c.rgb = (f * c.rgb + (255-f) * fog) >> 8;
    }
#if TEST != 0
    if ((flags & 64u) != 0u) {
        uint a = uint(c.a), ref = t0.z, test = modes & 7u;
        bool ok = test == 1u || (test == 2u && a < ref) || (test == 3u && a <= ref)
               || (test == 4u && a == ref) || (test == 5u && a >= ref)
               || (test == 6u && a > ref) || (test == 7u && a != ref);
        if (ok != (TEST == 1)) discard;
    }
#endif
    int a = (c.a & 255) | ((flags & 4096u) != 0u ? 128 : 0);
    result = vec4(clamp(c.rgb, 0, 255), a) / 255.0;
    factor = vec4(float(c.a & 255) / 128.0);
}
