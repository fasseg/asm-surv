/* GPU culling must never change the image: compares frames with and without it. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EXTRA = 20000, WARMUP = 20, SETTLE = 4, STEPS = 3 };
static const char *pak, *dir;
static int failures;
static char names[2][512];

/* Each pose is a teleport, so nearly everything on screen was hidden the frame before */
static const eng_camera poses[] = {
    { { 0, 3, 14 }, 0, 0, 1.1f, 0.05f },
    { { 30, 2, -30 }, 2.3f, -0.05f, 1.1f, 0.05f },
    { { 0, 60, 0 }, 0, -1.5f, 0.8f, 0.05f },
    { { -45, 1.2f, 40 }, -0.8f, 0.02f, 1.4f, 0.05f },
    { { 5, 4, 5 }, 4, 0.1f, 0.5f, 0.05f },
};
enum { POSES = sizeof poses / sizeof *poses };

static float rnd(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

static void on_init(void *user) {
    (void)user;
    if (eng_scene_load(pak, EXTRA)) eng_panic("test_render: cannot load the pak");
    eng_scene *s = eng_scene_get();
    srand(7);
    for (int i = 0; i < EXTRA; i++) {
        const uint64_t k = s->count++;
        const float a = rnd(0, 6.28f);
        s->px[k] = rnd(-100, 100); s->py[k] = rnd(0, 8); s->pz[k] = rnd(-100, 100);
        s->qx[k] = s->qz[k] = 0; s->qy[k] = sinf(a); s->qw[k] = cosf(a);
        s->scale[k] = rnd(0.1f, 0.6f);
        s->mesh[k] = 0;
    }
    eng_scene_changed();
}

static long same_files(const char *a, const char *b) {
    FILE *f = fopen(a, "rb"), *g = fopen(b, "rb");
    if (!f || !g) return -1;
    static unsigned char x[1 << 16], y[1 << 16];
    long diff = 0;
    for (;;) {
        const size_t n = fread(x, 1, sizeof x, f), m = fread(y, 1, sizeof y, g);
        if (n != m) return -1;
        if (!n) break;
        for (size_t i = 0; i < n; i++) diff += x[i] != y[i];
    }
    fclose(f); fclose(g);
    return diff;
}

/* Per pose: jump, shoot the very first frame, shoot after settling, shoot without culling */
static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    static int frame = -WARMUP;
    if (frame < 0) { frame++; return; } /* let the compositor settle on a window size */
    const int pose = frame / (SETTLE * STEPS), step = frame % (SETTLE * STEPS);
    if (step == 0 && pose > 0) {
        char first[512];
        snprintf(first, sizeof first, "%s/first.ppm", dir);
        const long a = same_files(first, names[1]), b = same_files(names[0], names[1]);
        printf("pose %d: first frame differs in %ld bytes, settled in %ld\n", pose - 1, a, b);
        failures += a != 0 || b != 0;
    }
    if (pose == POSES) { eng_quit(); return; }
    if (step == 0) {
        static char first[512];
        snprintf(first, sizeof first, "%s/first.ppm", dir);
        snprintf(names[0], sizeof names[0], "%s/pose%d_culled.ppm", dir, pose);
        snprintf(names[1], sizeof names[1], "%s/pose%d_all.ppm", dir, pose);
        eng_debug_set(0);
        eng_camera_set(&poses[pose]);
        eng_screenshot(first);
    }
    if (step == SETTLE) eng_screenshot(names[0]);
    if (step == 2 * SETTLE) { eng_debug_set(ENG_DEBUG_NO_CULLING); eng_screenshot(names[1]); }
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_render <pak> <output dir> [--validate]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    const eng_desc desc = {
        .title = "engine-asm render test", .width = 1280, .height = 720,
        .flags = argc > 3 && !strcmp(argv[3], "--validate") ? ENG_VALIDATION : 0,
        .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc);
    printf("render test: %s\n", rc || failures ? "FAIL" : "ok");
    return rc || failures;
}
