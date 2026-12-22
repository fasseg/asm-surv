#version 460
#include "fx.glsl"
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(location = 0) in vec2 uv;
layout(location = 1) flat in uint material;
void main() {
    const Material m = pc.g.materials.v[material];
    if (m.alphaCutoff <= 0.0 || m.baseTex == NO_TEXTURE) return;
    // Mips shrink coverage, so relax the cutoff with distance
    const vec2 size = vec2(textureSize(textures[nonuniformEXT(m.baseTex)], 0));
    const vec2 dx = dFdx(uv * size), dy = dFdy(uv * size);
    const float mip = max(0.0, 0.5 * log2(max(dot(dx, dx), dot(dy, dy))));
    const float a = texture(sampler2D(textures[nonuniformEXT(m.baseTex)], smp), uv).a * m.baseColor.a;
    // Small mips of twigs are half transparent all over. Dithered, they stay as airy as from near.
    if ((m.flags & 24u) != 0) {
        const float dither = 0.22 + 0.5 * ign(gl_FragCoord.xy, fxParams().frame);
        if (a < mix(m.alphaCutoff, dither, clamp(mip * 0.6 - 0.2, 0.0, 1.0))) discard;
        return;
    }
    if (a * (1.0 + mip * 0.25) < m.alphaCutoff) discard;
}
