/* Kernels against gcc -O3 -march=x86-64-v3, and job scaling. Median of many runs. */
#define _GNU_SOURCE
#include "engine.h"
#include "ref.h"
#include <math.h>
#include <sched.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

enum { TINY = 256, SMALL = 1024, LARGE = 100000, WORKERS = 64 };
static float *in[8], *out, planes[24];
static uint32_t *indices;
static eng_transforms tr;
static eng_spheres sp;
static uint64_t sink;

/* Repeats for a fixed time budget and takes the median run */
#define BUDGET_NS 150000000ull
#define MAX_RUNS 200000
static uint64_t runs[MAX_RUNS];
static int by_time(const void *a, const void *b) { const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return (x > y) - (x < y); }
#define TYPICAL(body) ({ uint32_t n_ = 0; const uint64_t stop_ = eng_time_ns() + BUDGET_NS; \
    for (uint64_t t_ = eng_time_ns(); t_ < stop_ && n_ < MAX_RUNS;) { \
        body; const uint64_t e_ = eng_time_ns(); runs[n_++] = e_ - t_; t_ = e_; } \
    qsort(runs, n_, sizeof *runs, by_time); (double)runs[n_ / 2]; })
static const char *filter = "";
#define VERSUS(name, n, loops, asm_call, ref_call) do { \
    if (!strstr(name, filter)) break; \
    const double b_ = TYPICAL(for (int l_ = 0; l_ < (loops); l_++) ref_call) / ((double)(n) * (loops)); \
    const double a_ = TYPICAL(for (int l_ = 0; l_ < (loops); l_++) asm_call) / ((double)(n) * (loops)); \
    printf("%-28s %8.3f %8.3f %7.2fx %s\n", name, a_, b_, b_ / a_, a_ < b_ ? "" : "SLOWER"); } while (0)

static float *floats(uint64_t n) { return aligned_alloc(64, (n * 4 + 63) & ~63ull); }

static void job_transforms(void *ctx, uint64_t b, uint64_t e, uint32_t w) { (void)ctx; (void)w; eng_transforms_build(&tr, out, b, e); }
static void job_stream(void *ctx, uint64_t b, uint64_t e, uint32_t w) { (void)ctx; (void)w; eng_transforms_stream(&tr, out, b, e); }
static void job_nop(void *ctx, uint64_t b, uint64_t e, uint32_t w) { (void)ctx; (void)b; (void)e; (void)w; }

/* bench [text]: only kernels whose name contains text, no scaling table */
int main(int argc, char **argv) {
    if (argc > 1) filter = argv[1];
    /* Kernels are compared on one fixed core: the first in our mask is a performance core */
    cpu_set_t all, one;
    sched_getaffinity(0, sizeof all, &all);
    CPU_ZERO(&one);
    for (int c = 0; c < CPU_SETSIZE; c++) if (CPU_ISSET(c, &all)) { CPU_SET(c, &one); break; }
    sched_setaffinity(0, sizeof one, &one);

    for (int i = 0; i < 8; i++) {
        in[i] = floats(LARGE);
        for (int k = 0; k < LARGE; k++) in[i][k] = (float)rand() / (float)RAND_MAX * (i < 3 ? 100.f : 1.f) - (i < 3 ? 50.f : 0.f);
    }
    out = floats(12 * LARGE);
    indices = aligned_alloc(64, 4 * (LARGE + 32));
    for (int i = 0; i < 12 * LARGE; i++) out[i] = 0;
    for (int i = 0; i < LARGE + 32; i++) indices[i] = 0;
    tr = (eng_transforms){ in[0], in[1], in[2], in[3], in[4], in[5], in[6], in[7] };
    sp = (eng_spheres){ in[0], in[1], in[2], in[3] };
    const eng_camera cam = { { 0, 0, 0 }, 0.5f, 0.2f, 1.2f, 0.1f };
    float m[16], a[16], b[16];
    eng_camera_matrix(&cam, 1.7f, m);
    eng_frustum_planes(m, planes);
    for (int i = 0; i < 16; i++) { a[i] = in[0][i]; b[i] = in[1][i]; }

    printf("%-28s %8s %8s %8s\n", "ns per item", "asm", "gcc", "speedup");
    VERSUS("transforms, 256 (L1)", TINY, 16, eng_transforms_build(&tr, out, 0, TINY), ref_transforms_build(&tr, out, 0, TINY));
    VERSUS("transforms, 1k (L2)", SMALL, 4, eng_transforms_build(&tr, out, 0, SMALL), ref_transforms_build(&tr, out, 0, SMALL));
    VERSUS("transforms, 100k", LARGE, 1, eng_transforms_build(&tr, out, 0, LARGE), ref_transforms_build(&tr, out, 0, LARGE));
    VERSUS("transforms, 100k streamed", LARGE, 1, eng_transforms_stream(&tr, out, 0, LARGE), ref_transforms_build(&tr, out, 0, LARGE));
    VERSUS("sphere culling, 1k", SMALL, 4, sink += eng_cull_spheres(&sp, planes, 0, SMALL, indices), sink += ref_cull_spheres(&sp, planes, 0, SMALL, indices));
    VERSUS("sphere culling, 100k", LARGE, 1, sink += eng_cull_spheres(&sp, planes, 0, LARGE, indices), sink += ref_cull_spheres(&sp, planes, 0, LARGE, indices));
    VERSUS("sincos, 1k (gcc: libm)", SMALL, 4, eng_sincos(in[0], out, out + SMALL, SMALL), ref_sincos(in[0], out, out + SMALL, SMALL));
    VERSUS("mat4 mul", 1, 1000, eng_mat4_mul(a + 0 * l_, m, b), ref_mat4_mul(a + 0 * l_, m, b));

    if (argc > 1) return 0;
    sched_setaffinity(0, sizeof all, &all);
    puts("\nworkers  100k cached us  scaling  100k streamed us  empty dispatch us");
    double base = 0;
    const uint32_t most = eng_jobs_init(0);
    eng_jobs_shutdown();
    for (uint32_t w = 0; w <= most; w++) {
        if (w) eng_jobs_init(w);
        const double t = TYPICAL(eng_parallel_for(job_transforms, 0, LARGE, 1024)) / 1000;
        const double s = TYPICAL(eng_parallel_for(job_stream, 0, LARGE, 1024)) / 1000;
        const double e = TYPICAL(eng_parallel_for(job_nop, 0, w + 1, 1)) / 1000;
        if (!w) base = t;
        printf("%7u  %14.1f  %6.2fx  %16.1f  %17.2f\n", w, t, base / t, s, e);
        if (w) eng_jobs_shutdown();
    }
    return sink == 42;
}
