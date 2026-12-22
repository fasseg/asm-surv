#version 460
// Sky, tonemapping and the text overlay.
#include "common.glsl"
layout(set = 1, binding = 0) uniform texture2D depthImage;
layout(set = 1, binding = 5) uniform texture2D hdr;
layout(location = 0) out vec4 outColor;

const uint TEXT_COLS = 24, TEXT_ROWS = 12, TEXT_SCALE = 3;

// 3x5 glyphs, top row in the high bits: 0-9, A-Z, dot, space
const uint FONT[38] = uint[](
    0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF,
    0x2BED, 0x6BAE, 0x3923, 0x6B6E, 0x79A7, 0x79A4, 0x396B, 0x5BED, 0x7497, 0x126A,
    0x5BAD, 0x4927, 0x5FED, 0x6B6D, 0x2B6A, 0x6BA4, 0x2B7B, 0x6BAD, 0x388E, 0x7492,
    0x5B6F, 0x5B6A, 0x5BFD, 0x5AAD, 0x5A92, 0x72A7, 0x0002, 0x0000);

vec3 aces(vec3 x) {  // Narkowicz 2015 fit
    return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    Globals g = pc.g;
    const ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 color;
    if (texelFetch(depthImage, p, 0).r == 0.0) {
        const vec2 ndc = gl_FragCoord.xy / vec2(textureSize(depthImage, 0)) * 2.0 - 1.0;
        const mat4 m = g.matrices[0];
        const vec3 x = vec3(m[0].x, m[1].x, m[2].x), y = vec3(m[0].y, m[1].y, m[2].y), z = vec3(m[0].w, m[1].w, m[2].w);
        const vec3 dir = normalize(z + x * ndc.x / (g.proj.x * g.proj.x) + y * ndc.y / (g.proj.y * g.proj.y));
        color = skyColor(dir) + SUN_COLOR * smoothstep(0.9995, 0.9998, dot(dir, g.sunDir)) * 4.0;
    } else {
        color = texelFetch(hdr, p, 0).rgb;
    }
    color = aces(color * 0.8);

    if (g.overlay != 0) {
        const uvec2 q = uvec2(p) / TEXT_SCALE - 3;
        const uvec2 cell = q / uvec2(4, 7), dot_ = q % uvec2(4, 7);
        if (all(greaterThanEqual(uvec2(p) / TEXT_SCALE, uvec2(3))) && cell.x < TEXT_COLS && cell.y < TEXT_ROWS) {
            color *= 0.35;
            const uint glyph = FONT[min(g.text.v[cell.y * TEXT_COLS + cell.x], 37u)];
            if (dot_.x < 3 && dot_.y < 5 && ((glyph >> (14 - dot_.y * 3 - dot_.x)) & 1) != 0) color = vec3(1.0, 0.85, 0.4);
        }
    }
    outColor = vec4(color, 1.0);
}
