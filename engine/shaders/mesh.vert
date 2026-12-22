#version 460
#include "common.glsl"

layout(location = 0) out vec3 worldPos;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec2 uv;
layout(location = 4) flat out uint material;

invariant gl_Position;

void main() {
    Globals g = pc.g;
    const uint id = g.remap.v[pc.phase * g.remapStride + gl_InstanceIndex];
    const Vertex v = g.vertices.v[gl_VertexIndex];
    const Transform t = g.transforms.v[id];
    worldPos = toWorld(t, vec4(v.pos, 1.0));
    normal = toWorld(t, vec4(octDecode(v.normal), 0.0));
    tangent = vec4(toWorld(t, vec4(octDecode(v.tangent), 0.0)), sign(v.handedness));
    uv = v.uv;
    material = g.meshes.v[g.meshIds.v[id]].material;
    gl_Position = phaseMatrix(g) * vec4(worldPos, 1.0);
}
