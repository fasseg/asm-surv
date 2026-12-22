#include "ref.h"
#include <math.h>

void ref_transforms_build(const eng_transforms *t, float *restrict out, uint64_t begin, uint64_t end) {
    const float *restrict px = t->px, *restrict py = t->py, *restrict pz = t->pz;
    const float *restrict qx = t->qx, *restrict qy = t->qy, *restrict qz = t->qz, *restrict qw = t->qw;
    const float *restrict sc = t->scale;
    for (uint64_t i = begin; i < end; i++) {
        const float x = qx[i], y = qy[i], z = qz[i], w = qw[i], s = sc[i];
        const float X = 2 * s * x, Y = 2 * s * y, Z = 2 * s * z;
        float *m = out + 12 * i;
        m[0] = s - z * Z - y * Y; m[1] = x * Y - w * Z;     m[2] = x * Z + w * Y;      m[3] = px[i];
        m[4] = x * Y + w * Z;     m[5] = s - z * Z - x * X; m[6] = y * Z - w * X;      m[7] = py[i];
        m[8] = x * Z - w * Y;     m[9] = y * Z + w * X;     m[10] = s - x * X - y * Y; m[11] = pz[i];
    }
}

uint64_t ref_cull_spheres(const eng_spheres *s, const float planes[24], uint64_t begin, uint64_t end, uint32_t *restrict out) {
    const float *restrict x = s->x, *restrict y = s->y, *restrict z = s->z, *restrict r = s->r;
    uint64_t n = 0;
    for (uint64_t i = begin; i < end; i++) {
        int visible = 1;
        for (int p = 0; p < 6; p++) {
            const float *q = planes + 4 * p;
            visible &= q[0] * x[i] + q[1] * y[i] + q[2] * z[i] + q[3] + r[i] >= 0;
        }
        out[n] = (uint32_t)i;
        n += visible;
    }
    return n;
}

void ref_sincos(const float *restrict a, float *restrict s, float *restrict c, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) {
        s[i] = sinf(a[i]);
        c[i] = cosf(a[i]);
    }
}

void ref_mat4_mul(float *restrict out, const float *restrict a, const float *restrict b) {
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            out[4 * c + r] = a[r] * b[4 * c] + a[4 + r] * b[4 * c + 1] + a[8 + r] * b[4 * c + 2] + a[12 + r] * b[4 * c + 3];
        }
    }
}
