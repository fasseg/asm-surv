// Shared layouts. Must match docs/pak_format.md and `struc globals` in src/inc/gfx.inc.
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require

const uint NO_TEXTURE = 0xffffffffu;

struct Vertex { vec3 pos; uint normal; vec2 uv; uint tangent; float handedness; };
struct Lod { uint firstIndex; uint indexCount; float error; uint zero; };
struct Mesh { vec4 sphere; uint vertexOffset; uint material; uint lodCount; uint firstBin; Lod lods[4]; };
struct Material {
    vec4 baseColor;
    vec3 emissive;
    float metallic;
    float roughness;
    float normalScale;
    float alphaCutoff;
    uint flags;
    uint baseTex, mrTex, normalTex, emissiveTex;
};
struct DrawCommand { uint indexCount, instanceCount, firstIndex; int vertexOffset; uint firstInstance; };
struct Transform { vec4 row[3]; };

layout(buffer_reference, scalar) readonly buffer Vertices { Vertex v[]; };
layout(buffer_reference, scalar) readonly buffer Meshes { Mesh v[]; };
layout(buffer_reference, scalar) readonly buffer Materials { Material v[]; };
layout(buffer_reference, scalar) readonly buffer Transforms { Transform v[]; };
layout(buffer_reference, scalar) readonly buffer Uints { uint v[]; };

layout(buffer_reference, scalar) buffer RwUints { uint v[]; };
layout(buffer_reference, scalar) buffer DrawCommands { DrawCommand v[]; };

const uint DEBUG_NO_OCCLUSION = 1u;
const uint DEBUG_NO_CULLING = 2u;
const uint DEBUG_NO_LOD = 4u;

layout(buffer_reference, scalar) readonly buffer Globals {
    mat4 viewProj;
    vec4 planes[6];
    vec3 camPos;
    float time;
    vec3 sunDir;
    uint instanceCount;
    Vertices vertices;
    Meshes meshes;
    Materials materials;
    Transforms transforms;
    Uints meshIds;
    RwUints visible;        // per instance: drawn last frame
    DrawCommands commands;  // binCount for each phase
    RwUints remap;          // instance ids, remapStride for each phase
    vec2 proj;              // x and y projection scale, both positive
    float near;
    float lodScale;         // world error / distance -> pixels
    uint remapStride;
    uint binCount;
    uint debug;
    uint pad;
};

layout(push_constant, scalar) uniform Push {
    Globals g;
    uint phase;             // 0 = visible last frame, 1 = newly visible
    uint param;
} pc;

vec3 octDecode(uint packed) {
    const vec2 p = unpackSnorm2x16(packed);
    vec3 n = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    const float t = max(-n.z, 0.0);
    n.xy -= vec2(n.x >= 0.0 ? t : -t, n.y >= 0.0 ? t : -t);
    return normalize(n);
}

vec3 toWorld(Transform t, vec4 p) {
    return vec3(dot(t.row[0], p), dot(t.row[1], p), dot(t.row[2], p));
}
