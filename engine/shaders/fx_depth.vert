#version 460
// Depth and shadow passes. uv and material only matter to fx_masked.frag.
#include "fx.glsl"
#include "fx_vertex.glsl"
layout(location = 0) out vec2 uv;
layout(location = 1) flat out uint material;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const uint id = g.remap.v[pc.phase * g.remapStride + gl_InstanceIndex];
    const Vertex v = g.vertices.v[gl_VertexIndex];
    material = g.meshes.v[g.meshIds.v[id]].material;
    uv = v.uv;
    const vec3 p = meshPosition(g, fx, g.transforms.v[id], v.pos, g.materials.v[material].flags, g.time, id);
    gl_Position = phaseMatrix(g) * vec4(p, 1.0);
}
