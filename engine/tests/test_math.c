#include "check.h"
#include "ref.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { N = 100 };
static float rnd(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }
static int near(float a, float b, float eps) { return fabsf(a - b) <= eps * (1 + fabsf(b)); }

/* Exact-size heap copies, so a sanitizer or guard page sees overreads */
static float *stream(uint64_t n, float lo, float hi) {
    float *p = malloc(n * sizeof *p + !n);
    for (uint64_t i = 0; i < n; i++) p[i] = rnd(lo, hi);
    return p;
}

typedef void (*build_fn)(const eng_transforms *, float *, uint64_t, uint64_t);
static void test_transforms(build_fn build, uint64_t begin, uint64_t end) {
    float *a[8];
    for (int i = 0; i < 8; i++) a[i] = stream(end, i == 7 ? 0.1f : -5, 5);
    for (uint64_t i = 0; i < end; i++) {
        const float len = sqrtf(a[3][i] * a[3][i] + a[4][i] * a[4][i] + a[5][i] * a[5][i] + a[6][i] * a[6][i]);
        for (int k = 3; k < 7; k++) a[k][i] /= len;
    }
    const eng_transforms t = { a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7] };
    _Alignas(32) float out[12 * (N + 8)];
    float ref[12 * (N + 8)];
    memset(out, 0x7f, sizeof out);
    memset(ref, 0x7f, sizeof ref);
    build(&t, out, begin, end);
    ref_transforms_build(&t, ref, begin, end);
    int same = 1;
    for (uint64_t i = 12 * begin; i < 12 * end; i++) same &= near(out[i], ref[i], 1e-5f);
    CHECK(same);
    CHECK(memcmp(out, ref, 48 * begin) == 0);                              /* nothing written before... */
    CHECK(memcmp(out + 12 * end, ref + 12 * end, 48 * (N + 8 - end)) == 0); /* ...or after the range */
    for (int i = 0; i < 8; i++) free(a[i]);
}

static void test_cull(const float planes[24], uint64_t begin, uint64_t end, uint64_t *visible) {
    float *x = stream(end, -60, 60), *y = stream(end, -60, 60), *z = stream(end, -60, 60), *r = stream(end, 0.1f, 4);
    const eng_spheres s = { x, y, z, r };
    uint32_t out[N + 8], ref[N + 8];
    const uint64_t n = eng_cull_spheres(&s, planes, begin, end, out);
    const uint64_t m = ref_cull_spheres(&s, planes, begin, end, ref);
    CHECK(n == m && memcmp(out, ref, n * sizeof *out) == 0);
    *visible += n;
    free(x); free(y); free(z); free(r);
}

static void to_clip(const float m[16], float x, float y, float z, float out[4]) {
    for (int i = 0; i < 4; i++) out[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
}

static void test_camera(void) {
    float m[16], c[4];
    /* Looking down -z, 90 degrees, 2:1 */
    const eng_camera front = { { 1, 2, 3 }, 0, 0, (float)M_PI_2, 0.5f };
    eng_camera_matrix(&front, 2, m);
    to_clip(m, 1, 2, -7, c); /* 10 ahead: centre, depth near / distance */
    CHECK(near(c[0] / c[3], 0, 1e-5f) && near(c[1] / c[3], 0, 1e-5f) && near(c[2] / c[3], 0.05f, 1e-5f) && near(c[3], 10, 1e-5f));
    to_clip(m, 21, 2, -7, c); /* right edge */
    CHECK(near(c[0] / c[3], 1, 1e-5f));
    to_clip(m, 1, 12, -7, c); /* top edge is -1 in Vulkan */
    CHECK(near(c[1] / c[3], -1, 1e-5f));
    to_clip(m, 1, 2, 2.5f, c); /* near plane has depth 1 */
    CHECK(near(c[2] / c[3], 1, 1e-5f));

    /* Positive yaw turns left, positive pitch looks up */
    const eng_camera turned = { { 0, 0, 0 }, (float)M_PI_2, 0, 1, 0.1f };
    eng_camera_matrix(&turned, 1, m);
    to_clip(m, -5, 0, 0, c);
    CHECK(near(c[0], 0, 1e-5f) && near(c[3], 5, 1e-5f));
    const eng_camera up = { { 0, 0, 0 }, 0, 0.5f, 1, 0.1f };
    eng_camera_matrix(&up, 1, m);
    to_clip(m, 0, 5 * sinf(0.5f), -5 * cosf(0.5f), c);
    CHECK(near(c[0], 0, 1e-5f) && near(c[1], 0, 1e-5f) && near(c[3], 5, 1e-5f));

    /* Points: planes and clip space must agree */
    const eng_camera cam = { { 3, -4, 5 }, 0.7f, -0.3f, 1.1f, 0.1f };
    float p[24];
    eng_camera_matrix(&cam, 1.6f, m);
    eng_frustum_planes(m, p);
    int agree = 1, inside = 0;
    for (int i = 0; i < 20000; i++) {
        const float x = rnd(-50, 50), y = rnd(-50, 50), z = rnd(-50, 50);
        to_clip(m, x, y, z, c);
        const float margin = fminf(fminf(c[3] - fabsf(c[0]), c[3] - fabsf(c[1])), c[3] - c[2]);
        if (fabsf(margin) < 1e-2f) continue;
        int in = 1;
        for (int k = 0; k < 6; k++) in &= p[4 * k] * x + p[4 * k + 1] * y + p[4 * k + 2] * z + p[4 * k + 3] >= 0;
        agree &= in == (margin > 0);
        inside += in;
    }
    CHECK(agree && inside > 100);
    for (int k = 0; k < 5; k++) CHECK(near(p[4 * k] * p[4 * k] + p[4 * k + 1] * p[4 * k + 1] + p[4 * k + 2] * p[4 * k + 2], 1, 1e-5f));

    uint64_t visible = 0;
    for (uint64_t n = 0; n <= N; n++) test_cull(p, n / 3, n, &visible);
    CHECK(visible > 50);
}

void test_math(void) {
    srand(1);
    for (uint64_t n = 0; n <= N; n++) {
        test_transforms(eng_transforms_build, 0, n);
        test_transforms(eng_transforms_build, n / 2, n);
        test_transforms(eng_transforms_stream, 0, n);
        test_transforms(eng_transforms_stream, n / 4 * 2, n);
    }
    test_camera();

    float a[16], b[16], out[16], ref[16];
    for (int i = 0; i < 16; i++) { a[i] = rnd(-3, 3); b[i] = rnd(-3, 3); }
    ref_mat4_mul(ref, a, b);
    CALL(eng_mat4_mul, out, a, b);
    int same = 1;
    for (int i = 0; i < 16; i++) same &= near(out[i], ref[i], 1e-5f);
    eng_mat4_mul(a, a, b);
    for (int i = 0; i < 16; i++) same &= near(a[i], ref[i], 1e-5f);
    CHECK(same);

    float worst = 0;
    for (uint64_t n = 0; n < 2000; n++) {
        const uint64_t len = n % 19;
        float *in = stream(len, n < 1000 ? -10 : -8000, n < 1000 ? 10 : 8000), s[32], c[32];
        s[len] = c[len] = 42;
        eng_sincos(in, s, c, len);
        CHECK(s[len] == 42 && c[len] == 42);
        for (uint64_t i = 0; i < len; i++) {
            worst = fmaxf(worst, fmaxf(fabsf(s[i] - (float)sin((double)in[i])), fabsf(c[i] - (float)cos((double)in[i]))));
        }
        free(in);
    }
    printf("sincos worst error %.2e\n", (double)worst);
    CHECK(worst < 1e-6f);

    /* ABI of kernels that take scalars or many arguments */
    const eng_transforms t = { a, a, a, a, a, a, a, a };
    float big[12 * 8];
    CALL4(eng_transforms_build, &t, big, 0, 5);
    CALL(eng_frustum_planes, a, big, 0);
    CALL4(eng_sincos, a, big, big + 16, 13);
}
