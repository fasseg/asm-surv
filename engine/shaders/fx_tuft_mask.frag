#version 460
#include "fx.glsl"
layout(set = 0, binding = 0) uniform sampler smp;
layout(set = 0, binding = 1) uniform texture2D textures[];
layout(location = 0) in vec3 uvUp;
void main() {
    const uint t = fxParams().grassTex;
    const vec2 uv = uvUp.xy, size = vec2(textureSize(textures[nonuniformEXT(t)], 0));
    const vec2 dx = dFdx(uv * size), dy = dFdy(uv * size);
    const float mip = max(0.0, 0.5 * log2(max(dot(dx, dx), dot(dy, dy))));
    if (texture(sampler2D(textures[nonuniformEXT(t)], smp), uv).a * (1.0 + mip * 0.3) < 0.42) discard;
    // A ragged foot instead of the straight edge of the picture
    if (uvUp.z < 0.13 * hashf(uint(uv.x * 700.0) * 31u + uint(uv.y * 4.0))) discard;
}
