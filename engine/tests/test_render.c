/* GPU culling must never change the image: compares frames with and without it.
 * Surfaces at exactly the same depth are drawn in no fixed order, so their pixels vary even
 * without culling. Several unculled frames find those pixels. Everything else must match. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EXTRA = 20000, WARMUP = 20, SETTLE = 4, REFS = 8, MAX_TIES = 16 };
static const char *pak, *dir;
static int failures;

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

typedef struct { unsigned w, h; unsigned char *rgb; } image;
static image first, settled, refs[REFS];

static void load(image *im, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fscanf(f, "P6 %u %u 255", &im->w, &im->h) != 2) eng_panic("test_render: bad screenshot");
    fgetc(f);
    const size_t size = (size_t)im->w * im->h * 3;
    im->rgb = realloc(im->rgb, size);
    if (!im->rgb || fread(im->rgb, 1, size, f) != size) eng_panic("test_render: short screenshot");
    fclose(f);
}

static void compare(int pose) {
    const unsigned w = refs[0].w, h = refs[0].h;
    int resized = first.w != w || first.h != h || settled.w != w || settled.h != h;
    for (int r = 1; r < REFS; r++) resized |= refs[r].w != w || refs[r].h != h;
    if (resized) { printf("pose %d: the window was resized\n", pose); failures++; return; }
    long ties = 0, bad_first = 0, bad_settled = 0;
    for (size_t i = 0; i < (size_t)w * h * 3; i += 3) {
        int tie = 0;
        for (int r = 1; r < REFS; r++) tie |= memcmp(refs[0].rgb + i, refs[r].rgb + i, 3) != 0;
        if (tie) { ties++; continue; }
        bad_first += memcmp(refs[0].rgb + i, first.rgb + i, 3) != 0;
        bad_settled += memcmp(refs[0].rgb + i, settled.rgb + i, 3) != 0;
    }
    printf("pose %d: wrong pixels: %ld in the first frame, %ld settled (%ld depth ties)\n", pose, bad_first, bad_settled, ties);
    failures += bad_first || bad_settled || ties > MAX_TIES;
}

/* Per pose: jump, shoot the very first frame, shoot after settling, shoot without culling */
static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    static int frame = -WARMUP, pose;
    static char path[512];
    if (frame < 0) { frame++; return; } /* let the compositor settle on a window size */
    snprintf(path, sizeof path, "%s/shot.ppm", dir);
    if (frame == 1) load(&first, path);
    if (frame == SETTLE + 1) load(&settled, path);
    if (frame > SETTLE + 1) load(&refs[frame - SETTLE - 2], path);
    if (frame == SETTLE + 1 + REFS) {
        compare(pose++);
        frame = 0;
        if (pose == POSES) { eng_quit(); return; }
    }
    if (frame == 0) { eng_debug_set(0); eng_camera_set(&poses[pose]); }
    if (frame == SETTLE + 1) eng_debug_set(ENG_DEBUG_NO_CULLING);
    if (frame == 0 || frame >= SETTLE) eng_screenshot(path);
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
