#version 460
// Premultiplied output: rgb + (1 - a) * background
#include "fx.glsl"
#include "fx_light.glsl"
layout(location = 0) in vec2 uv;
layout(location = 1) in vec4 color;
layout(location = 2) in vec3 worldPos;
layout(location = 3) flat in uint kind;
layout(location = 4) flat in float glow;
layout(location = 5) flat in vec3 ambient;
layout(location = 6) flat in float shape;
layout(location = 0) out vec4 outColor;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const float r = length(uv);
    float a = color.a;
    if (kind == 0u) {         // smoke: noisy puff
        const float n = fbm(uv * 1.6 + worldPos.xz * 0.7, 4);
        a *= smoothstep(1.0, 0.25, r + (n - 0.45) * 0.7);
    } else if (kind == 1u) {  // glowing dot or spark
        a *= exp(-r * r * 5.0) * smoothstep(1.0, 0.7, r);
    } else if (kind == 2u) {  // chip: a shard with one corner off, no two alike, its edge one pixel soft
        const vec2 q = vec2(uv.x + uv.y * (shape - 0.5) * 0.8, uv.y);
        const float d = max(max(abs(q.x) * (1.0 + 0.5 * shape), abs(q.y)), 0.75 * (q.x * sign(shape - 0.5) + q.y) + 0.55 * fract(shape * 5.0));
        a *= clamp((0.8 - d) / max(fwidth(d), 1e-4), 0.0, 1.0);
    } else if (kind == 3u) {  // ring
        a *= smoothstep(0.2, 0.0, abs(r - 0.8));
    } else if (kind == 4u) {  // flame tongue
        const float n = vnoise(uv * 2.2 + vec2(worldPos.x * 3.0, g.time * 5.0));
        a *= smoothstep(1.0, 0.1, r + n * 0.5);
    } else if (kind == 5u) {  // drop or small puff: round, with a soft rim
        a *= smoothstep(1.0, 0.5, r);
    } else if (kind == 100u) {
        a *= smoothstep(1.0, 0.3, r);
    } else if (kind == 101u) {
        a *= (1.0 - abs(uv.x)) * (1.0 - abs(uv.y));
    }
    if (a < 0.003) discard;
    const float viewZ = 1.0 / gl_FragCoord.w;
    if (kind != 102u) {       // soft where it meets geometry
        const float d = texelFetch(depthImage, ivec2(gl_FragCoord.xy), 0).r;
        const float scene = d > 0.0 ? g.near / d : 1e5;
        const float soft = kind == 0u || kind == 4u ? 0.6 : kind == 5u ? 0.15 : 0.05;
        a *= clamp((scene - viewZ) / soft, 0.0, 1.0) * clamp((viewZ - g.near) * 3.0, 0.0, 1.0);
    }
    vec3 light = vec3(1.0);
    if (glow < 1.0) {
        light = ambient + fx.env.sunColor * sunShadow(g, worldPos, vec3(0, 1, 0), 0.5, 1) * hollowSun(fx, worldPos, g.sunDir) * 0.22;
        const uint cluster = clusterAt(gl_FragCoord.xy / fx.renderSize, viewZ), count = min(g.clusters.v[cluster], 16u);
        for (uint i = 1; i <= count; i++) {
            const Light l = g.lights.v[g.clusters.v[cluster + i]];
            const vec3 d = l.pos - worldPos;
            const float d2 = dot(d, d), x = d2 / (l.radius * l.radius);
            if (x < 1.0) light += l.color * (1.0 - x) * (1.0 - x) / (d2 + 0.3) * 0.2;
        }
    }
    const vec3 base = color.rgb * color.rgb;
    outColor = vec4(base * (light * (1.0 - min(glow, 1.0)) + glow) * a, kind == 1u || kind == 4u ? a * 0.3 : a);
}
