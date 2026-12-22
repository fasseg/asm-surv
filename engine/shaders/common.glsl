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

const uint DEBUG_NO_SHADOWS = 8u;

struct Light { vec3 pos; float radius; vec3 color; float pad; };
layout(buffer_reference, scalar) readonly buffer Lights { Light v[]; };

// Phases: 0 visible last frame, 1 newly visible, 2.. one per shadow cascade, then the cells of the indoor light
const uint CASCADES = 3, CELL_PHASE = 2 + CASCADES;
const float SHADOW_SIZE = 2048.0;

// Light clusters: screen tiles by logarithmic depth slices, each a count plus indices
const uvec3 CLUSTERS = uvec3(16, 9, 24);
const uint CLUSTER_STRIDE = 64;
const float CLUSTER_NEAR = 0.5;
const float CLUSTER_FAR = 200.0;

layout(buffer_reference, scalar) readonly buffer Globals {
    mat4 matrices[1 + CASCADES];          // world to clip: camera, then cascades
    vec4 planes[(2 + CASCADES) * 6];      // five each, the last six bound the indoor light's cells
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
    Lights lights;
    RwUints clusters;
    vec2 proj;              // x and y projection scale, both positive
    float near;
    float lodScale;         // world error / distance -> pixels
    uint remapStride;
    uint binCount;
    uint debug;
    uint lightCount;
    vec4 cascadeTexel;      // world size of a shadow texel per cascade
    Uints text;             // overlay glyphs, TEXT_COLS * TEXT_ROWS
    uint overlay;
    uint staticMeshes;      // meshes from here on are skinned copies
    uint binStride;         // commands a phase takes, see binBits
    uint opaqueBins;        // the first bins, drawn without the alpha test
};

layout(push_constant, scalar) uniform Push {
    Globals g;
    uint phase;
    uint param;
} pc;

// Behind a phase's binCount commands lie bits for the bins that got instances, then for each 1024 bins how many
// of them did, opaque and other. Behind all phases the same again: there the commands with instances are gathered
// for drawing, and where the bits were their number is, first of the opaque ones, then of the rest.
uint binBits(Globals g, uint phase) { return (phase * g.binStride + g.binCount) * 5; }   // index into RwUints(g.commands)
uint binSums(Globals g, uint phase) { return binBits(g, phase) + (g.binCount + 63) / 64 * 2; }
const uint PHASES = 3 + CASCADES;

mat4 phaseMatrix(Globals g) { return g.matrices[pc.phase < 2 ? 0 : pc.phase - 1]; }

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

const vec3 SUN_COLOR = vec3(5.0, 4.6, 4.0);

vec3 skyColor(vec3 dir) {
    const vec3 horizon = vec3(0.55, 0.66, 0.80), zenith = vec3(0.12, 0.26, 0.58), ground = vec3(0.16, 0.14, 0.12);
    return dir.y > 0.0 ? mix(horizon, zenith, sqrt(dir.y)) : mix(horizon, ground, min(-dir.y * 6.0, 1.0));
}
