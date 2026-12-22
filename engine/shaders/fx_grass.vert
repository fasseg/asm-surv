#version 460
#include "fx.glsl"
#include "fx_grass.glsl"
layout(location = 0) out vec3 worldPos;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec3 color;
layout(location = 3) out vec4 clipNow;
layout(location = 4) out vec4 clipBefore;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const Blade b = fx.blades.v[gl_InstanceIndex];
    const BladeVertex v = bladeVertex(g, fx, b, gl_VertexIndex, g.time);
    worldPos = v.pos;
    normal = v.normal;
    color = v.color;
    clipNow = fx.view * vec4(v.pos, 1.0);
    clipBefore = fx.prevView * vec4(bladeVertex(g, fx, b, gl_VertexIndex, fx.prevTime).pos, 1.0);
    gl_Position = g.matrices[0] * vec4(v.pos, 1.0);
}
