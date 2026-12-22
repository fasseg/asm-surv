/* Places with a direction, and what else the posing of arms and held things needs. */
#pragma once
#include "app/assets.h"

typedef struct xform { vec3 p; quat q; } xform;
#define NO_TURN ((quat){ 0, 0, 0, 1 })
static inline xform at(float x, float y, float z) { return (xform){ { x, y, z }, NO_TURN }; }
static inline quat inverse(quat q) { return (quat){ -q.x, -q.y, -q.z, q.w }; }
static inline xform mul(xform a, xform b) { return (xform){ v3_add(a.p, quat_rotate(a.q, b.p)), quat_mul(a.q, b.q) }; }
static inline xform inv(xform a) { const quat q = inverse(a.q); return (xform){ v3_mul(quat_rotate(q, a.p), -1), q }; }
static inline quat blend(quat a, quat b, float t) {
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t, r = 1 - t;
    const quat q = { a.x * r + b.x * s, a.y * r + b.y * s, a.z * r + b.z * s, a.w * r + b.w * s };
    const float l = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w + 1e-12f);
    return (quat){ q.x * l, q.y * l, q.z * l, q.w * l };
}
static inline xform mix(xform a, xform b, float t) { return (xform){ v3_lerp(a.p, b.p, t), blend(a.q, b.q, t) }; }
/* Degrees: up, left and counter-clockwise are positive */
static inline quat degrees(float pitch, float yaw, float roll) {
    const float k = PI_F / 180;
    return quat_mul(quat_mul(quat_axis(v3(0, 1, 0), yaw * k), quat_axis(v3(1, 0, 0), pitch * k)), quat_axis(v3(0, 0, 1), roll * k));
}
static inline quat from_axes(vec3 x, vec3 y, vec3 z) {
    const float t = x.x + y.y + z.z;
    quat q;
    if (t > 0) { const float s = 0.5f / sqrtf(t + 1); q = (quat){ (y.z - z.y) * s, (z.x - x.z) * s, (x.y - y.x) * s, 0.25f / s }; }
    else if (x.x > y.y && x.x > z.z) { const float s = 2 * sqrtf(1 + x.x - y.y - z.z); q = (quat){ 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s }; }
    else if (y.y > z.z) { const float s = 2 * sqrtf(1 + y.y - x.x - z.z); q = (quat){ (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s }; }
    else { const float s = 2 * sqrtf(1 + z.z - x.x - y.y); q = (quat){ (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s }; }
    return q;
}
static inline vec3 beside(vec3 v, vec3 dir) { return v3_mad(v, dir, -v3_dot(v, dir)); }
static inline quat quat_between(vec3 a, vec3 b) {
    a = v3_norm(a); b = v3_norm(b);
    const vec3 axis = v3_cross(a, b);
    const float w = 1 + v3_dot(a, b), n = 1 / sqrtf(maxf(v3_dot(axis, axis) + w * w, 1e-9f));
    return (quat){ axis.x * n, axis.y * n, axis.z * n, w * n };
}
