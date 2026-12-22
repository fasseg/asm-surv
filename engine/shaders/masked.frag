#version 460
#include "common.glsl"
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(location = 3) in vec2 uv;
layout(location = 4) flat in uint material;

void main() {
    const Material m = pc.g.materials.v[material];
    float alpha = m.baseColor.a;
    if (m.baseTex != NO_TEXTURE) alpha *= texture(sampler2D(textures[nonuniformEXT(m.baseTex)], smp), uv).a;
    if (alpha < m.alphaCutoff) discard;
}
