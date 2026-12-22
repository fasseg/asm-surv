#version 460
#include "fx.glsl"
layout(location = 0) out vec2 at;
layout(location = 1) flat out uint index;
const vec2 CORNERS[6] = vec2[](vec2(0, 0), vec2(0, 1), vec2(1, 0), vec2(1, 0), vec2(0, 1), vec2(1, 1));
void main() {
    Fx fx = fxParams();
    index = gl_VertexIndex / 6;
    const Quad q = fx.quads.v[index];
    at = CORNERS[gl_VertexIndex % 6];
    vec2 p = mix(q.rect.xy, q.rect.zw, at);
    if ((q.kind & 255u) == 4u) {   // line from xy to zw, border pixels wide
        const vec2 d = q.rect.zw - q.rect.xy, n = normalize(vec2(-d.y, d.x) + 1e-6) * q.border * 0.5;
        p = mix(q.rect.xy, q.rect.zw, at.y) + n * (at.x * 2.0 - 1.0);
    }
    gl_Position = vec4(p / fx.outputSize * 2.0 - 1.0, 0.0, 1.0);
}
