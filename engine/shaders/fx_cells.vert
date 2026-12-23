#version 460
// What stands in the scene, drawn into the cells of the indoor light along the axis in pc.param: a pixel is
// the line through the centres of a row of cells, the depth where along it.
#include "fx.glsl"
#include "fx_vertex.glsl"
layout(location = 0) out vec2 uv;
layout(location = 1) flat out uint material;
layout(location = 2) out float along;
layout(location = 3) out float facing;   // the normal along the axis
void main() {
    Globals g = pc.g;
    Fx fx = fxParams();
    const uint id = g.remap.v[pc.phase * g.remapStride + gl_InstanceIndex];
    const Vertex v = g.vertices.v[gl_VertexIndex];
    material = g.meshes.v[g.meshIds.v[id]].material;
    uv = v.uv;
    along = facing = 0.0;
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
    if ((g.materials.v[material].flags & (PLANT | CARD | IMPOSTOR)) != 0) return;   // plants sway, and light gets through them
    const vec3 p = toWorld(g.transforms.v[id], vec4(v.pos, 1.0)) / GI_CELL - vec3(fx.giOrigin);
    const vec3 q = pc.param == 0 ? p.zyx : pc.param == 1 ? p.xzy : p;
    along = q.z;
    const vec3 n = toWorld(g.transforms.v[id], vec4(octDecode(v.normal), 0.0));
    facing = pc.param == 0 ? n.x : pc.param == 1 ? n.y : n.z;
    gl_Position = vec4(q.xy / float(GI_SIZE.x) * 2.0 - 1.0, q.z / float(pc.param == 1 ? GI_SIZE.y : GI_SIZE.x), 1.0);
}
