/* Shared basics: maths, random numbers, logging. No engine dependency. */
#pragma once
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define PI_F 3.14159265f

typedef struct vec3 { float x, y, z; } vec3;
typedef struct quat { float x, y, z, w; } quat;

static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float smoothf(float a, float b, float v) { const float t = clampf((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
static inline int mini(int a, int b) { return a < b ? a : b; }
static inline int maxi(int a, int b) { return a > b ? a : b; }
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static inline vec3 v3(float x, float y, float z) { return (vec3){ x, y, z }; }
static inline vec3 v3_add(vec3 a, vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec3 v3_sub(vec3 a, vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec3 v3_mul(vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline vec3 v3_mad(vec3 a, vec3 b, float s) { return v3(a.x + b.x * s, a.y + b.y * s, a.z + b.z * s); }
static inline float v3_dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec3 v3_cross(vec3 a, vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float v3_len(vec3 a) { return sqrtf(v3_dot(a, a)); }
static inline float v3_dist(vec3 a, vec3 b) { return v3_len(v3_sub(a, b)); }
static inline vec3 v3_norm(vec3 a) { const float l = v3_len(a); return l > 1e-9f ? v3_mul(a, 1 / l) : v3(0, 0, 0); }
static inline vec3 v3_lerp(vec3 a, vec3 b, float t) { return v3_mad(a, v3_sub(b, a), t); }

/* Yaw 0 looks down -z, positive yaw turns left (counter-clockwise from above), as in the engine. */
static inline quat quat_yaw(float yaw) { return (quat){ 0, sinf(yaw * 0.5f), 0, cosf(yaw * 0.5f) }; }
static inline vec3 yaw_rotate(vec3 v, float yaw) {
    const float s = sinf(yaw), c = cosf(yaw);
    return v3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}
static inline vec3 look_dir(float yaw, float pitch) {
    return v3(-sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch));
}
static inline quat quat_mul(quat a, quat b) {
    return (quat){ a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                   a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static inline quat quat_axis(vec3 axis, float angle) {
    const float s = sinf(angle * 0.5f);
    return (quat){ axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f) };
}
static inline vec3 quat_rotate(quat q, vec3 v) {
    const vec3 u = v3(q.x, q.y, q.z), t = v3_mul(v3_cross(u, v), 2);
    return v3_add(v3_mad(v, t, q.w), v3_cross(u, t));
}

/* Deterministic random numbers (PCG32). Simulation code uses sim->rng only. */
typedef struct rng { u64 state; } rng;
static inline u32 rng_u32(rng *r) {
    const u64 old = r->state;
    r->state = old * 6364136223846793005ull + 1442695040888963407ull;
    const u32 x = (u32)(((old >> 18) ^ old) >> 27), rot = (u32)(old >> 59);
    return x >> rot | x << (-rot & 31);
}
static inline rng rng_seed(u64 seed) { rng r = { seed * 0x9e3779b97f4a7c15ull + 0x853c49e6748fea9bull }; (void)rng_u32(&r); return r; }
static inline float rng_f(rng *r) { return (float)(rng_u32(r) >> 8) * 0x1p-24f; }              /* [0, 1) */
static inline float rng_range(rng *r, float lo, float hi) { return lo + (hi - lo) * rng_f(r); }
static inline u32 rng_below(rng *r, u32 n) { return n ? (u32)((u64)rng_u32(r) * n >> 32) : 0; }

static inline u32 hash_u32(u32 x) { x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; return x ^ x >> 16; }
static inline u32 hash_str(const char *s) { u32 h = 2166136261u; while (*s) h = (h ^ (u8)*s++) * 16777619u; return h; }
u64 hash_bytes(const void *data, size_t size, u64 seed);

/* Log lines also reach the in-game console once a sink is set. */
void log_msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_sink(void (*sink)(const char *line));
_Noreturn void die(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
