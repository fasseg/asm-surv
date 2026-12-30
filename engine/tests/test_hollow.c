/* Hollows: a passage of air into a hillside of 30 degrees, and a turned pit in the plain.
 * The ground must be open where its surface runs through a hollow and nowhere else: not above the passage where it
 * lies deep, not beside the pit, and not from far away. What stands in the passage must be dark while the same thing
 * under whole ground is lit as by the open sky, also from further off than the indoor light reaches. The sun
 * does not get there either, though ground that faces it casts no shadow on what is below. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 513, CUBE = 2, SETTLE = 70 };
#define X0 200.f                       /* away from what the pak has standing in the middle */
static const char *pak, *dir;
static float heights[N * N];
static uint32_t splat[N * N];
static int failed, seen[32];
static uint64_t block;

/* The passage runs from its mouth at z = 0 to z = -20, 4 m wide and 3 m high. The pit lies turned by 45 degrees. */
static const eng_hollow hollows[2] = {
    { { X0, 1.5f, -10 }, 0, { 2, 1.5f, 10 }, 1 },
    { { X0 + 60, 0, 60 }, 0.70710678f, { 4, 2, 1 }, 0.70710678f },
};
/* All in the view of the indoor light alone: the ground under the open sky is grey there, what lies in a hollow black,
 * whatever the sun does */
typedef struct shot { int open, debug; eng_camera cam; } shot;
static const shot shots[] = {
    { 0, 8, { { X0, 1.5f, 8 }, 0, 0, 1.1f, 0.05f } },              /* 0, 1: into the mouth */
    { 1, 8, { { X0, 1.5f, 8 }, 0, 0, 1.1f, 0.05f } },
    { 0, 2, { { X0, 1.5f, 300 }, 0, 0, 0.2f, 0.05f } },           /* 2, 3: the mouth from 300 m, in the view of the normals */
    { 1, 2, { { X0, 1.5f, 300 }, 0, 0, 0.2f, 0.05f } },
    { 0, 8, { { X0, 20, -15 }, 0, -1.5f, 1.1f, 0.05f } },          /* 4, 5: down at the hill over the passage */
    { 1, 8, { { X0, 20, -15 }, 0, -1.5f, 1.1f, 0.05f } },
    { 0, 8, { { X0 + 60, 30, 60 }, 0, -1.5707963f, 1.1f, 0.05f } },          /* 6, 7: down at the pit */
    { 1, 8, { { X0 + 60, 30, 60 }, 0, -1.5707963f, 1.1f, 0.05f } },
    { 0, 8, { { X0, 1.5f, -8 }, 0, 0, 1.1f, 0.05f } },             /* 8, 9: the light on the block at the passage's end */
    { 1, 8, { { X0, 1.5f, -8 }, 0, 0, 1.1f, 0.05f } },
    { 1, 8, { { X0, 1.5f, 14 }, 0, 0, 0.3f, 0.05f } },             /* 10: the same from beyond the indoor light's reach */
    { 1, 8, { { X0, 1.5f, 300 }, 0, 0, 0.2f, 0.05f } },           /* 11: and the mouth from 300 m */
    { 0, 0, { { X0, 1.5f, -8 }, 0, 0, 1.1f, 0.05f } },             /* 12, 13: the block as it is seen, with the sun */
    { 1, 0, { { X0, 1.5f, -8 }, 0, 0, 1.1f, 0.05f } },
    { 0, 0, { { X0, 1.5f, 300 }, 0, 0, 0.2f, 0.05f } },           /* 14, 15: the mouth from 300 m as it is seen */
    { 1, 0, { { X0, 1.5f, 300 }, 0, 0, 0.2f, 0.05f } },
};
enum { SHOTS = sizeof shots / sizeof *shots };

static void on_init(void *user) {
    (void)user;
    if (eng_scene_load(pak, 64)) eng_panic("test_hollow: cannot load the pak");
    for (int z = 0; z < N; z++) for (int x = 0; x < N; x++) {
        const float wz = (float)(z - N / 2) * 2;
        heights[z * N + x] = wz < 0 ? -wz * 0.57735f - 0.05f : -0.05f;
        splat[z * N + x] = 0x0000000fu;
    }
    eng_ground ground[10];
    for (int i = 0; i < 10; i++) ground[i] = (eng_ground){ 0, 1, 2, 3 };
    eng_terrain_set(heights, splat, N, 2, ground);
    eng_scene *s = eng_scene_get();
    const uint64_t k = block = s->count;                                 /* a block that closes the passage's end, another under the pit */
    for (int i = 0; i < 2; i++) {
        s->px[k + i] = i ? X0 + 60 : X0; s->py[k + i] = i ? -7 : 1.5f; s->pz[k + i] = i ? 60 : -21.5f;
        s->qx[k + i] = s->qy[k + i] = s->qz[k + i] = 0; s->qw[k + i] = 1; s->scale[k + i] = i ? 12 : 4; s->mesh[k + i] = CUBE; s->tint[k + i] = 0x80ffffff;
    }
    s->count += 2;
    eng_scene_touch(k, 2, 0);
    eng_env *e = eng_env_get();
    *e = (eng_env){ .sun_color = { 17, 15.5f, 13.5f }, .ambient = 1, .cloud_cover = 0.3f, .exposure = 1, .saturation = 1,
                    .tint = { 1, 1, 1 }, .sky_sun = { 0.4f, 0.8f, 0.4f }, .water_level = -100 };
    eng_sun_set(e->sky_sun);
}

/* The brightest channel, or one of them, averaged over a few pixels around a place given from the picture's middle */
static int channel(int shot, int dx, int dy, int which) {
    char path[512];
    unsigned w, h;
    snprintf(path, sizeof path, "%s/hollow%02d.ppm", dir, shot);
    FILE *f = fopen(path, "rb");
    if (!f || fscanf(f, "P6 %u %u 255", &w, &h) != 2 || fgetc(f) < 0) return -1000;
    const long start = ftell(f);
    int sum = 0;
    for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
        fseek(f, start + (long)((((int)h / 2 - dy + y) * (int)w + (int)w / 2 + dx + x) * 3), SEEK_SET);
        int top = 0;
        for (int i = 0; i < 3; i++) { const int c = fgetc(f); if (which < 0 ? c > top : i == which) top = c; }
        sum += top;
    }
    fclose(f);
    return sum / 25;
}
static int level(int shot, int dx, int dy) { return channel(shot, dx, dy, -1); }
static void expect(int ok, const char *what, int a, int b) {
    printf("%-58s %4d %4d  %s\n", what, a, b, ok ? "ok" : "FAIL");
    if (!ok) failed = 1;
}

static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    static int frame;
    const int shot = frame / SETTLE, at = frame % SETTLE;
    if (shot == SHOTS) {
        /* 20 pixels are 2.1 m on the plain from 30 m above: along the pit and across it */
        const int closed = level(0, 0, 0), open = level(1, 0, 0);
        expect(abs(open - closed) > 25, "the mouth is open from near", closed, open);
        expect(!seen[0] && seen[1], "the block in the passage is seen through it", seen[0], seen[1]);
        /* The hill's normal has much green, the block's none */
        expect(channel(2, 0, 0, 1) > 200 && abs(channel(3, 0, 0, 1) - channel(2, 0, 0, 1)) < 6, "but not from 300 m: there the ground is whole", channel(2, 0, 0, 1), channel(3, 0, 0, 1));
        expect(level(11, 0, 0) < 30 && level(14, 0, 0) > 2 * level(15, 0, 0) + 20, "and dark where the mouth is, in the sun too", level(14, 0, 0), level(15, 0, 0));
        expect(abs(level(5, 0, 0) - level(4, 0, 0)) < 6, "the hill above the passage is whole", level(4, 0, 0), level(5, 0, 0));
        expect(abs(level(7, 0, 0) - level(6, 0, 0)) > 25, "the pit is open", level(6, 0, 0), level(7, 0, 0));
        expect(abs(level(7, 20, 20) - level(6, 20, 20)) > 25, "along its turn as well", level(6, 20, 20), level(7, 20, 20));
        expect(abs(level(7, 20, -20) - level(6, 20, -20)) < 6, "but not across it", level(6, 20, -20), level(7, 20, -20));
        expect(level(8, 0, 0) > 100, "under whole ground a thing has the sky's light", level(8, 0, 0), 0);
        expect(level(9, 0, 0) < 30, "in a hollow it is dark 20 m from the mouth", level(9, 0, 0), 0);
        expect(level(10, 0, 0) < 30, "also seen from beyond the indoor light", level(10, 0, 0), 0);
        expect(level(12, 0, 0) > 100 && level(13, 0, 0) < 30, "and the sun does not get there", level(12, 0, 0), level(13, 0, 0));
        eng_quit();
        return;
    }
    if (at == 0) {
        eng_hollows_set(hollows, shots[shot].open ? 2 : 0);
        eng_gfx_set(&(eng_gfx){ 1, 1, 2048, 120, 2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, (uint32_t)shots[shot].debug, 2, 0 });
        eng_camera_set(&shots[shot].cam);
        eng_gfx_reset_history();
    }
    if (at == SETTLE - 1) seen[shot] = eng_seen(block, 1);
    if (at == SETTLE - 4) {
        static char path[512];
        snprintf(path, sizeof path, "%s/hollow%02d.ppm", dir, shot);
        eng_screenshot(path);
    }
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_hollow <pak> <output dir> [--validate]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    const eng_desc desc = {
        .title = "engine-asm hollow test", .width = 640, .height = 360,
        .flags = ENG_FX | ENG_HEADLESS | (argc > 3 && !strcmp(argv[3], "--validate") ? ENG_VALIDATION : 0),
        .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc) || failed;
    printf("hollow test: %s\n", rc ? "FAIL" : "ok");
    return rc;
}
