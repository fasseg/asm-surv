#version 460
#include "fx.glsl"
#include "fx_grass.glsl"
layout(location = 0) out vec3 uvUp;
layout(location = 1) out vec3 worldPos;
layout(location = 2) out vec3 normal;
layout(location = 3) out vec3 tangent;
layout(location = 4) flat out vec2 look;     // distance fade, shade
layout(location = 5) flat out uint ground;
layout(location = 6) out vec4 clipNow;
layout(location = 7) out vec4 clipBefore;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const Blade b = fx.blades.v[gl_InstanceIndex];
    const TuftVertex v = tuftVertex(g, fx, b, gl_VertexIndex, g.time);
    uvUp = vec3(v.uv, v.up);
    worldPos = v.pos;
    normal = v.normal;
    tangent = v.tangent;
    look = vec2(unpackUnorm4x8(b.packed).w, v.shade);
    // The layer that covers most of the ground lends its colour to the foot
    const uvec2 c = uvec2(b.pos.xz / fx.terrainStep + float(fx.terrainN - 1) * 0.5 + 0.5);
    const uint w = fx.splat.v[c.y * fx.terrainN + c.x];
    ground = 0;
    for (uint i = 1; i < 8; i++) if ((w >> (i * 4) & 15u) > (w >> (ground * 4) & 15u)) ground = i;
    clipNow = fx.view * vec4(v.pos, 1.0);
    clipBefore = fx.prevView * vec4(tuftVertex(g, fx, b, gl_VertexIndex, fx.prevTime).pos, 1.0);
    gl_Position = g.matrices[0] * vec4(v.pos, 1.0);
}
