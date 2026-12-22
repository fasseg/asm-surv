#version 460
#include "common.glsl"

invariant gl_Position;  // the colour pass compares for equal depth

void main() {
    Globals g = pc.g;
    const uint id = g.remap.v[pc.phase * g.remapStride + gl_InstanceIndex];
    const vec3 worldPos = toWorld(g.transforms.v[id], vec4(g.vertices.v[gl_VertexIndex].pos, 1.0));
    gl_Position = phaseMatrix(g) * vec4(worldPos, 1.0);
}
