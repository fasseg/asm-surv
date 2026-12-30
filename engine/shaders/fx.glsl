// Shared by the fx renderer (ENG_FX). Layouts match `struc fx_params` in src/inc/fx.inc
// and eng_env, eng_gfx, eng_sprite, eng_line, eng_ui_quad in include/engine.h.
#include "common.glsl"

struct Env {
    vec3 sunColor; float ambient;
    vec3 fogColor; float fogDensity;
    float fogFalloff, fogBase, cloudCover, cloudDark;
    vec2 wind; float windStrength, waterLevel;
    float waveHeight, waterMurk, rain, snow;
    float wetness, snowCover, dust, stars;
    float exposure, saturation, vignette, grain;
    vec3 tint; float tintStrength;
    vec3 skySun; float flash;
};
struct Gfx {
    float renderScale; uint taa, shadowSize; float shadowDistance;
    uint ao, ssr, fog, bloom;
    uint clouds, water; float grassDensity, grassDistance;
    float lodBias, sharpen, motionBlur; uint vsync;
    uint anisotropy; float mipBias, brightness; uint debugView;
    uint indoor, spare;
};
struct Ground { uint base, normal, mr; float tile; };
struct Sprite { vec3 pos; float size; vec3 vel; float rot; uint color; float glow; uint kind; float stretch; };
struct Line { vec3 a; uint color; vec3 b; float width; };
struct Quad { vec4 rect, uv; uint color, color2, tex, kind; float radius, border, p0, p1; };
struct Blade { vec3 pos; uint packed; };
struct SkinVertex { uint bones, weights; };
struct SkinJob { uint src, dst, count, skinFirst; uint firstBone, pad0, pad1, pad2; };

layout(buffer_reference, scalar) readonly buffer Floats { float v[]; };
layout(buffer_reference, scalar) buffer RwFloats { float v[]; };
layout(buffer_reference, scalar) buffer RwVertices { Vertex v[]; };
layout(buffer_reference, scalar) readonly buffer Sprites { Sprite v[]; };
layout(buffer_reference, scalar) readonly buffer Lines { Line v[]; };
layout(buffer_reference, scalar) readonly buffer Quads { Quad v[]; };
layout(buffer_reference, scalar) buffer Blades { Blade v[]; };
layout(buffer_reference, scalar) readonly buffer SkinVertices { SkinVertex v[]; };
layout(buffer_reference, scalar) readonly buffer SkinJobs { SkinJob v[]; };

layout(buffer_reference, scalar) readonly buffer Fx {
    mat4 view;           // world to clip without jitter
    mat4 prevView;
    vec2 jitter;         // in ndc
    vec2 prevJitter;
    vec2 renderSize, outputSize;
    vec3 prevCamPos;
    uint frame;
    float dt, terrainStep;
    uint terrainN, historyIndex;
    Env env;
    Gfx gfx;
    Ground ground[10];
    Floats heights;
    Uints splat;
    RwFloats state;      // ST_*
    Transforms prevTransforms;
    Uints tints;
    Sprites sprites;
    Lines lines;
    Quads quads;
    Blades blades;
    RwUints blocks;      // visible terrain blocks, TERRAIN_BLOCKS for each view
    DrawCommands fxDraws; // terrain per view, blades, tufts
    SkinVertices skinVertices;
    SkinJobs skinJobs;
    Transforms bones;
    uint spriteCount, lineCount, quadCount, skinCount;
    float prevTime;
    uint reset;          // history is useless: first frame, resize or camera cut
    uint grassTex, grassNormalTex;   // tufts, NO_TEXTURE for blades alone
    uint noiseTex, hollowCount;      // tiling noise, NO_TEXTURE for no weathering. How many hollows there are
    Floats roof;   // 32x32 wrapping cells of 0.75 m: height below which it stays dry, then 256x256 bits: no grass, then Hollows
    uint giSpare[2];
    ivec3 giOrigin;      // lowest cell of the indoor light's window
    uint giPad;
    ivec3 giBefore;      // the same a frame ago
    uint giFlags;        // 1 the cells are laid out again, 2 none of them holds light yet
};

// The fx address sits right behind the engine's own globals
layout(buffer_reference, scalar) readonly buffer FxLink { uint before[254]; Fx fx; };
Fx fxParams() { return FxLink(pc.g).fx; }

// Images, all in general layout. FX_* must match src/inc/fx.inc
const uint FX_HDR = 0, FX_VELOCITY = 1, FX_NORMAL = 2, FX_AO_RAW = 3, FX_AO = 4, FX_SCENE = 5;
const uint FX_HISTORY = 6, FX_BLOOM = 8, FX_SKY = 14, FX_CLOUDS = 15, FX_ENV = 16, FX_CLOUD_SHADE = 17, FX_IMAGES = 18;
const uint BLOOM_LEVELS = 6;
layout(set = 1, binding = 0) uniform texture2D depthImage;
layout(set = 1, binding = 6) uniform texture2D fxTex[FX_IMAGES];
layout(set = 1, binding = 8) uniform sampler samplers[5];   // linear clamp, then repeat with anisotropy 1, 4, 8, 16
layout(set = 1, binding = 9) uniform texture3D fogTex[2];
#ifdef FX_WRITE
layout(set = 1, binding = 7) uniform writeonly image2D fxImg[FX_IMAGES];
layout(set = 1, binding = 10) uniform writeonly image3D fogImg[2];
#endif

const uint ST_EXPOSURE = 0, ST_AMBIENT = 4;    // ambient cube: +x -x +y -y +z -z, 3 floats each
const uint ST_OPEN = 1;                        // how much of the sky's light the camera's place has: 1 outdoors
const uint ST_SKY_CUBE = 96;                   // the same of the bare sky, behind the draw commands
const uint ST_CLOUDS = 24;                     // time and camera xz of each cloud map slot
const uint ST_CLOUD_SHADE = 33;                // corner and cloud cover of the map of the clouds' shade
const uint ST_CLOUD_LIGHT = 36;                // the light the map in work is drawn with, 28 floats, ends at FXG_DRAWS
const uint TERRAIN_LEVELS = 6, TERRAIN_BLOCKS = 256;
const float BLOCK_QUADS = 32.0;
const uint FOG_W = 128, FOG_H = 72, FOG_D = 64;
const uint ST_AMBIENT_MEAN = 114;              // the ambient cube's light from all sides at once
// Indoor light, see fx_gi.comp. The cells wrap: cell (x, y, z) of the world sits at its coordinates modulo the size.
const ivec3 GI_SIZE = ivec3(96, 32, 96);
const float GI_CELL = 0.5;
// A cell's sides: 2 * axis towards plus, the next towards minus, five bits each. A side is closed by what lies
// between the cell's centre and the next one's, and the bits say where: 0..3 in which eighth of the way, 4 in
// the further half.
const uint GI_SIDES = 0x3fffffffu, GI_SOLID = 1u << 30, GI_SKY = 1u << 31;
uint giSideBit(float t) { return t < 0.5 ? 1u << uint(max(t, 0.0) * 8.0) : 16u; }   // t: 0 at this centre, 1 at the next
bool giOpen(uint bits, uint side) { return (bits >> (side * 5) & 31u) == 0; }
uvec3 giPlus(uint bits) { return uvec3(bits, bits >> 10, bits >> 20) & 31u; }
uvec3 giMinus(uint bits) { return uvec3(bits >> 5, bits >> 15, bits >> 25) & 31u; }
float giClosed(uint bits) { return dot(vec3(notEqual(giPlus(bits), uvec3(0))) + vec3(notEqual(giMinus(bits), uvec3(0))), vec3(1.0)); }
layout(set = 1, binding = 11) uniform texture3D giTex;   // rgb light from lamps and sun patches, a the share of the sky's
layout(set = 1, binding = 12) uniform utexture3D giCellTex;
ivec3 giWrap(ivec3 cell) { return cell - GI_SIZE * ivec3(floor(vec3(cell) / vec3(GI_SIZE))); }
const float PI = 3.14159265;
const float FOG_NEAR = 0.5, FOG_FAR = 160.0;

uint hash(uint x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ x >> 16; }
float hashf(uint x) { return float(hash(x) >> 8) * (1.0 / 16777216.0); }
float ign(vec2 p, uint frame) {  // interleaved gradient noise, shifted per frame
    p += 5.588238 * float(frame & 63u);
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}
float vnoise(vec2 p) {
    const ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    #define NOISE_AT(a, b) hashf(uint(i.x + (a)) * 1597334677u ^ uint(i.y + (b)) * 3812015801u)
    return mix(mix(NOISE_AT(0, 0), NOISE_AT(1, 0), f.x), mix(NOISE_AT(0, 1), NOISE_AT(1, 1), f.x), f.y);
}
float fbm(vec2 p, int octaves) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < octaves; i++) { s += a * vnoise(p); p = mat2(1.6, 1.2, -1.2, 1.6) * p + 17.3; a *= 0.5; }
    return s;
}
vec2 octEncode(vec3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
}
vec3 octDecode2(vec2 p) {
    vec3 n = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    const float t = max(-n.z, 0.0);
    n.xy -= vec2(n.x >= 0.0 ? t : -t, n.y >= 0.0 ? t : -t);
    return normalize(n);
}
// View ray with unit length along the view axis, from ndc without jitter
vec3 viewRay(Globals g, Fx fx, vec2 ndc) {
    const mat4 m = fx.view;
    const vec3 x = vec3(m[0].x, m[1].x, m[2].x), y = vec3(m[0].y, m[1].y, m[2].y), z = vec3(m[0].w, m[1].w, m[2].w);
    return z + x * ndc.x / (g.proj.x * g.proj.x) + y * ndc.y / (g.proj.y * g.proj.y);
}
vec2 skyUv(vec3 d) {
    const float v = d.y >= 0.0 ? 0.5 + 0.5 * sqrt(d.y) : 0.5 - 0.5 * sqrt(-d.y);
    return vec2(atan(d.z, d.x) / (2.0 * PI) + 0.5, clamp(v, 0.004, 0.996));
}
vec3 skyMap(vec3 d) {
    // Repeat in x by hand, the seam is hidden by clamping half a texel in
    vec2 uv = skyUv(d);
    uv.x = clamp(uv.x, 0.5 / 256.0, 1.0 - 0.5 / 256.0);
    return textureLod(sampler2D(fxTex[FX_SKY], samplers[0]), uv, 0.0).rgb;
}
// The surroundings for reflections: sky, clouds and the lit ground over longitude and height, in
// ENV_LEVELS rows of growing blur. A column on either side repeats the far one.
const uint ENV_W = 64, ENV_H = 32, ENV_LEVELS = 6;
vec3 envLevel(vec3 d, float level) {
    const float u = atan(d.z, d.x) / (2.0 * PI) + 0.5, v = clamp(d.y * 0.5 + 0.5, 0.5 / float(ENV_H), 1.0 - 0.5 / float(ENV_H));
    return textureLod(sampler2D(fxTex[FX_ENV], samplers[0]), vec2((u * float(ENV_W) + 1.0) / float(ENV_W + 2), (v + level) / float(ENV_LEVELS)), 0.0).rgb;
}
vec3 envMap(vec3 d, float roughness) {
    const float level = clamp((roughness - 0.2) / 0.16, 0.0, float(ENV_LEVELS - 1)), low = floor(level);
    const float u = atan(d.z, d.x) / (2.0 * PI) + 0.5, v = clamp(d.y * 0.5 + 0.5, 0.5 / float(ENV_H), 1.0 - 0.5 / float(ENV_H));
    const vec2 uv = vec2((u * float(ENV_W) + 1.0) / float(ENV_W + 2), (v + low) / float(ENV_LEVELS));
    const vec3 a = textureLod(sampler2D(fxTex[FX_ENV], samplers[0]), uv, 0.0).rgb;
    if (level == low) return a;
    return mix(a, textureLod(sampler2D(fxTex[FX_ENV], samplers[0]), uv + vec2(0.0, 1.0 / float(ENV_LEVELS)), 0.0).rgb, level - low);
}
vec3 ambientCube(Fx fx, vec3 n) {
    const vec3 w = n * n;
    vec3 c = vec3(0.0);
    for (uint a = 0; a < 3; a++) {
        const uint i = ST_AMBIENT + (a * 2 + (n[a] < 0.0 ? 1 : 0)) * 3;
        c += w[a] * vec3(fx.state.v[i], fx.state.v[i + 1], fx.state.v[i + 2]);
    }
    return c;
}
float terrainHeight(Fx fx, vec2 xz) {   // same triangles as terrain_height in the game
    const float n = float(fx.terrainN - 1);
    const vec2 p = clamp(xz / fx.terrainStep + n * 0.5, vec2(0.0), vec2(n - 0.001));
    const uvec2 i = uvec2(p);
    const vec2 f = p - vec2(i);
    const uint k = i.y * fx.terrainN + i.x;
    const float h10 = fx.heights.v[k + 1], h01 = fx.heights.v[k + fx.terrainN];
    if (f.x + f.y < 1.0) { const float h = fx.heights.v[k]; return h + (h10 - h) * f.x + (h01 - h) * f.y; }
    const float h = fx.heights.v[k + fx.terrainN + 1];
    return h + (h01 - h) * (1.0 - f.x) + (h10 - h) * (1.0 - f.y);
}
// Hollows: boxes of air under the ground's surface, turned about the upright axis, see eng_hollows_set.
// Where the surface runs through one there is no ground. They lie behind the roof's data, after the box around them all.
struct Hollow { vec3 center; float s; vec3 half_; float c; };
layout(buffer_reference, scalar) readonly buffer Hollows { uint before[3072]; vec3 lo; float pad0; vec3 hi; float pad1; Hollow v[64]; };
float hollowDistance(Hollow h, vec3 p) {   // to its nearest side, negative inside
    const vec3 d = p - h.center;
    const vec3 l = abs(vec3(h.c * d.x - h.s * d.z, d.y, h.s * d.x + h.c * d.z)) - h.half_;
    return max(l.x, max(l.y, l.z));
}
float hollowAt(Fx fx, vec3 p) {            // negative in a hollow
    if (fx.hollowCount == 0) return 1.0;
    Hollows hs = Hollows(fx.roof);
    if (any(lessThan(p, hs.lo)) || any(greaterThan(p, hs.hi))) return 1.0;
    float d = 1.0;
    for (uint i = 0; i < fx.hollowCount; i++) d = min(d, hollowDistance(hs.v[i], p));
    return d;
}
// The sun in a hollow: it comes in by the open air alone, where the ground's surface runs through the hollow. The
// shadow map cannot say so, the ground that faces the sun casts no shadow on what lies below it. 1 or 0
float hollowSun(Fx fx, vec3 p, vec3 toSun) {
    if (fx.hollowCount == 0) return 1.0;
    Hollows hs = Hollows(fx.roof);
    if (any(lessThan(p, hs.lo)) || any(greaterThan(p, hs.hi))) return 1.0;
    float t = 0.0;
    for (int hop = 0; hop < 6; hop++) {             // from hollow to hollow while the ray is in one
        const vec3 q = p + toSun * (t + 0.02);
        float leaves = -1.0;
        for (uint i = 0; i < fx.hollowCount; i++) {
            const Hollow h = hs.v[i];
            const vec3 d = q - h.center, l = vec3(h.c * d.x - h.s * d.z, d.y, h.s * d.x + h.c * d.z);
            if (any(greaterThanEqual(abs(l), h.half_))) continue;
            const vec3 ld = vec3(h.c * toSun.x - h.s * toSun.z, toSun.y, h.s * toSun.x + h.c * toSun.z);
            const vec3 side = (sign(ld) * h.half_ - l) / (abs(ld) + 1e-6) * sign(ld);
            leaves = max(leaves, min(side.x, min(side.y, side.z)));
        }
        if (leaves < 0.0) break;
        t += leaves + 0.02;
    }
    if (t == 0.0) return 1.0;
    const vec3 e = p + toSun * t;
    return e.y < terrainHeight(fx, e.xz) ? 0.0 : 1.0;
}
// Fog on a segment of the view ray, analytic, for everything beyond the froxels
float heightFog(Env e, vec3 origin, vec3 dir, float t) {
    const float k = e.fogFalloff, h = origin.y - e.fogBase;
    const float base = e.fogDensity * exp(clamp(-h * k, -20.0, 3.0));
    const float d = dir.y * k * t;
    return base * t * (abs(d) > 1e-3 ? (1.0 - exp(clamp(-d, -20.0, 20.0))) / d : 1.0);
}
float phaseMie(float c, float g) { const float d = 1.0 + g * g - 2.0 * g * c; return (1.0 - g * g) / (4.0 * PI * d * sqrt(d)); }
