#version 460
#include "fx.glsl"
#include "fx_vertex.glsl"
layout(location = 0) out vec3 worldPos;
layout(location = 1) out vec3 normal;
layout(location = 2) out vec4 tangent;
layout(location = 3) out vec2 uv;
layout(location = 4) flat out uint material;
layout(location = 5) flat out uint tint;
layout(location = 6) out vec4 clipNow;
layout(location = 7) out vec4 clipBefore;
layout(location = 8) out vec3 paint;
layout(location = 9) out vec3 localPos;
invariant gl_Position;
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const uint id = g.remap.v[pc.phase * g.remapStride + gl_InstanceIndex];
    const Vertex v = g.vertices.v[gl_VertexIndex];
    const Transform t = g.transforms.v[id];
    material = g.meshes.v[g.meshIds.v[id]].material;
    const uint flags = g.materials.v[material].flags;
    worldPos = meshPosition(g, fx, t, v, flags, g.time);
    normal = toWorld(t, vec4(octDecode(v.normal), 0.0));
    tangent = vec4(toWorld(t, vec4(octDecode(v.tangent), 0.0)), sign(v.handedness));
    if ((flags & IMPOSTOR) != 0) {
        bool shown;
        const vec3 d = impostorAxis(g, t, octDecode(v.normal), shown);
        normal = toWorld(t, vec4(d, 0.0));
        tangent = vec4(toWorld(t, vec4(d.z, 0.0, -d.x, 0.0)), sign(v.handedness));
    }
    uv = v.uv;
    const uint bits = floatBitsToUint(v.handedness);
    paint = vec3(bits >> 15 & 255u, bits >> 7 & 255u, bits & 127u) / vec3(255.0, 255.0, 127.0);
    localPos = v.pos;
    tint = fx.tints.v[id];
    clipNow = fx.view * vec4(worldPos, 1.0);
    clipBefore = fx.prevView * vec4(meshPosition(g, fx, fx.prevTransforms.v[id], v, flags, fx.prevTime), 1.0);
    gl_Position = phaseMatrix(g) * vec4(worldPos, 1.0);
}
