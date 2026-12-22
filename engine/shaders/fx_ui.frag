#version 460
// kind bits 0-7: 0 rounded box, 1 image, 2 distance field glyph, 3 arc, 4 line, 5 map of the terrain. Bits 8-31: clip index + 1.
#include "fx.glsl"
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(location = 0) in vec2 at;
layout(location = 1) flat in uint index;
layout(location = 0) out vec4 outColor;
vec4 srgb(uint c) { const vec4 v = unpackUnorm4x8(c); return vec4(pow(v.rgb, vec3(2.2)), v.a); }
// Colours of the splat's layers on a map: sand, dust, grass, forest floor, rock, snow, mud, rubble
const vec3 LAYERS[8] = vec3[](vec3(0.60, 0.51, 0.34), vec3(0.52, 0.34, 0.19), vec3(0.27, 0.29, 0.12), vec3(0.13, 0.17, 0.08),
                              vec3(0.27, 0.25, 0.23), vec3(0.74, 0.78, 0.82), vec3(0.17, 0.15, 0.08), vec3(0.22, 0.20, 0.19));
vec3 layersAt(Fx fx, vec2 xz) {
    const float n = float(fx.terrainN - 1);
    const uvec2 i = uvec2(clamp(xz / fx.terrainStep + n * 0.5 + 0.5, vec2(0.0), vec2(n)));
    const uint w = fx.splat.v[i.y * fx.terrainN + i.x];
    vec4 sum = vec4(0.0);
    for (uint k = 0; k < 8; k++) sum += vec4(LAYERS[k], 1.0) * float(w >> (k * 4u) & 15u);
    return sum.w > 0.0 ? sum.rgb / sum.w : LAYERS[0];
}
// Relief lit from the north-west, water by depth, a contour every 20 m, stronger every 100
vec3 terrainMap(Fx fx, vec2 xz, float metres, float water) {
    const float e = max(metres, fx.terrainStep) * 0.75;
    const float h = terrainHeight(fx, xz), west = terrainHeight(fx, xz - vec2(e, 0)), east = terrainHeight(fx, xz + vec2(e, 0));
    const float north = terrainHeight(fx, xz - vec2(0, e)), south = terrainHeight(fx, xz + vec2(0, e));
    vec3 c = vec3(0.0);
    for (int k = 0; k < 9; k++) c += layersAt(fx, xz + (vec2(k % 3, k / 3) - 1.0) * metres * 0.45) / 9.0;
    const vec2 slope = vec2(west - east, north - south) / (2.0 * e);
    const vec3 normal = normalize(vec3(slope.x, 0.8, slope.y));
    c *= 0.35 + 0.95 * max(dot(normal, normalize(vec3(-0.6, 0.75, -0.6))), 0.0);
    const float mean = (h * 2.0 + west + east + north + south) / 6.0, steep = max(length(slope), 0.02);
    const vec2 step_ = vec2(20.0, 100.0), off = abs(fract(mean / step_ - 0.5) - 0.5) * step_ / steep / metres;     // pixels to the next line
    const vec2 lines = clamp(1.2 - off, 0.0, 1.0) * smoothstep(0.03, 0.12, steep) * vec2(0.22, 0.4);
    c *= 1.0 - max(lines.x, lines.y);
    const float deep = water - mean, shore = clamp(1.4 - abs(deep) / steep / metres, 0.0, 1.0) * smoothstep(0.004, 0.02, length(slope));
    c = mix(c, mix(vec3(0.075, 0.17, 0.19), vec3(0.018, 0.05, 0.075), clamp(deep / 14.0, 0.0, 1.0)), clamp(deep * 2.0 + 0.5, 0.0, 1.0));
    return mix(c, vec3(0.55, 0.60, 0.55), shore * 0.35);
}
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
    else if (kind == 5u) {
        const vec2 across = (q.uv.zw - q.uv.xy) / size;
        c.rgb *= terrainMap(fx, mix(q.uv.xy, q.uv.zw, at), max(abs(across.x), abs(across.y)), q.p0);
    }
    if (c.a <= 0.0) discard;
    outColor = vec4(c.rgb * c.a, c.a);
}
