#version 460
// fx_tuft.vert with only what the mask needs
#include "fx.glsl"
#include "fx_grass.glsl"
layout(location = 0) out vec3 uvUp;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const TuftVertex v = tuftVertex(g, fx, fx.blades.v[gl_InstanceIndex], gl_VertexIndex, g.time);
    uvUp = vec3(v.uv, v.up);
    gl_Position = g.matrices[0] * vec4(v.pos, 1.0);
}
