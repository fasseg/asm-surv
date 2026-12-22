#version 460
// kind bits 0-7: 0 rounded box, 1 image, 2 distance field glyph, 3 arc, 4 line. Bits 8-31: clip index + 1.
#include "fx.glsl"
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(location = 0) in vec2 at;
layout(location = 1) flat in uint index;
layout(location = 0) out vec4 outColor;
vec4 srgb(uint c) { const vec4 v = unpackUnorm4x8(c); return vec4(pow(v.rgb, vec3(2.2)), v.a); }
void main() {
    Fx fx = fxParams();
    const Quad q = fx.quads.v[index];
    const uint clip = q.kind >> 8;
    if (clip != 0) {
        const vec4 r = fx.quads.v[clip - 1].rect;
        if (any(lessThan(gl_FragCoord.xy, r.xy)) || any(greaterThan(gl_FragCoord.xy, r.zw))) discard;
    }
    const vec2 size = q.rect.zw - q.rect.xy, p = (at - 0.5) * size;
    const uint kind = q.kind & 255u;
    vec4 c = mix(srgb(q.color), srgb(q.color2), kind == 0u && q.p1 > 0.0 ? smoothstep(0.0, 1.0, at.x) : at.y);   // p1: across instead of down
    if (kind == 0u) {
        const vec2 d = abs(p) - size * 0.5 + q.radius;
        const float dist = length(max(d, vec2(0.0))) + min(max(d.x, d.y), 0.0) - q.radius;
        float a = clamp(0.5 - dist, 0.0, 1.0);
        if (q.border > 0.0) a *= clamp(dist + q.border + 0.5, 0.0, 1.0);
        if (q.p0 > 0.0) a = max(a, exp(-max(dist, 0.0) * max(dist, 0.0) / (q.p0 * q.p0)) * 0.6);
        c.a *= a;
    } else if (kind == 1u) {
        c *= textureLod(sampler2D(textures[nonuniformEXT(q.tex)], samplers[0]), mix(q.uv.xy, q.uv.zw, at), q.p0);
    } else if (kind == 2u) {
        const float d = textureLod(sampler2D(textures[nonuniformEXT(q.tex)], samplers[0]), mix(q.uv.xy, q.uv.zw, at), 0.0).r;
        const float range = max(q.p0, 1.0);          // spread in screen pixels
        const float a = clamp((d - 0.5 + q.p1) * range * 2.0 + 0.5, 0.0, 1.0);
        c.a *= a;
    } else if (kind == 3u) {
        const float r = length(p), outer = size.x * 0.5;
        const float turn = fract(atan(p.x, -p.y) / (2.0 * PI) + 1.0);
        c.a *= clamp(outer - r + 0.0, 0.0, 1.0) * clamp(r - (outer - q.border), 0.0, 1.0) * (turn >= q.p0 && turn <= q.p1 ? 1.0 : 0.0);
    } else if (kind == 4u) {
        c.a *= clamp((0.5 - abs(at.x - 0.5)) * q.border, 0.0, 1.0);
    }
    if (c.a <= 0.0) discard;
    outColor = vec4(c.rgb * c.a, c.a);
}
