/* Draws every feature of the ENG_FX renderer once, switching the settings between shots.
 * Run with --validate it proves the passes are used correctly; the shots are for looking at. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 513, SETTLE = 40 };
static const char *pak, *dir;
static uint32_t skinned, clothes;
static uint64_t figure;
static int unseen_wrong;
static float heights[N * N];
static uint32_t splat[N * N];

static const eng_gfx presets[] = {
    { 1, 1, 2048, 120, 2, 1, 1, 1, 2, 2, 12, 40, 1, 0.3f, 0, 0, 2, 0, 1, 0, 2, 0 },
    { 0.6f, 1, 2048, 120, 1, 1, 1, 1, 1, 1, 8, 30, 1, 0.5f, 0.5f, 0, 1, 0, 1, 0, 1, 0 },
    { 0.5f, 0, 1024, 60, 0, 0, 0, 0, 0, 0, 0, 0, 0.5f, 0, 0, 1, 0, 1, 1, 0, 1, 0 },
    { 1, 1, 4096, 200, 3, 2, 1, 1, 2, 2, 20, 60, 1, 0.3f, 1, 0, 3, 0, 1, 0, 2, 0 },
};
enum { PRESETS = sizeof presets / sizeof *presets };
static const eng_camera poses[] = {
    { { 0, 14, 40 }, 0, -0.1f, 1.1f, 0.05f },
    { { -34, 9, -30 }, -2.3f, -0.12f, 1.1f, 0.05f },
    { { 0, 3, 0 }, 1.5f, 0.05f, 1.1f, 0.05f },
};
enum { POSES = sizeof poses / sizeof *poses };

static void on_init(void *user) {
    (void)user;
    if (eng_scene_load(pak, 2048)) eng_panic("test_fx: cannot load the pak");
    eng_scene *s = eng_scene_get();
    for (int z = 0; z < N; z++) for (int x = 0; x < N; x++) {
        const float wx = (float)(x - N / 2) * 2, wz = (float)(z - N / 2) * 2;
        const float r = sqrtf(wx * wx + wz * wz);
        float h = 6 * sinf(wx * 0.021f) * cosf(wz * 0.017f) + 40 * fmaxf(0, (r - 150) / 300);
        const float flat = fminf(1, fmaxf(0, (r - 25) / 40));
        heights[z * N + x] = h * flat - 0.05f;
        splat[z * N + x] = h > 14 ? 0x000000f0u : h > 1 ? 0x0000000fu : 0x00000f00u;
    }
    eng_ground ground[10];
    for (int i = 0; i < 10; i++) ground[i] = (eng_ground){ 0, 1, 2, 3 };
    eng_terrain_set(heights, splat, N, 2, ground);

    static eng_skin_vertex skin[65536];
    for (int i = 0; i < 65536; i++) skin[i] = (eng_skin_vertex){ { 0, 1, 0, 0 }, { 128, 127, 0, 0 } };
    eng_skin_vertices_set(skin, 65536);
    skinned = eng_skin_create(0, 0, 1024);
    clothes = eng_skin_create(0, 0, 1024);
    if (skinned == ENG_NO_MESH || clothes == ENG_NO_MESH) eng_panic("test_fx: no skinned mesh");
    const uint64_t k = figure = s->count;
    for (int i = 0; i < 2; i++) {
        s->px[k + i] = (float)i * 3; s->py[k + i] = 2; s->pz[k + i] = 30;
        s->qx[k + i] = s->qy[k + i] = s->qz[k + i] = 0; s->qw[k + i] = 1; s->scale[k + i] = 1; s->mesh[k + i] = i ? clothes : skinned; s->tint[k + i] = 0x80ffffff;
    }
    s->px[k + 2] = 0; s->py[k + 2] = 14; s->pz[k + 2] = 80;    /* a cube behind the first camera */
    s->qx[k + 2] = s->qy[k + 2] = s->qz[k + 2] = 0; s->qw[k + 2] = 1; s->scale[k + 2] = 1; s->mesh[k + 2] = 2; s->tint[k + 2] = 0x80ffffff;
    s->mesh[k + 3] = ENG_NO_MESH;
    s->count += 4;
    eng_scene_touch(k, 4, 0);

    eng_env *e = eng_env_get();
    *e = (eng_env){
        .sun_color = { 17, 15.5f, 13.5f }, .ambient = 1, .fog_color = { 0.6f, 0.65f, 0.7f }, .fog_density = 0.0015f,
        .fog_falloff = 0.03f, .cloud_cover = 0.4f, .cloud_dark = 0.2f, .wind = { 1, 0 }, .wind_strength = 0.4f,
        .water_level = -2, .wave_height = 0.2f, .water_murk = 0.3f, .exposure = 1, .saturation = 1, .vignette = 0.2f,
        .tint = { 1, 1, 1 }, .sky_sun = { 0.4f, 0.8f, 0.4f },
    };
    eng_sun_set(e->sky_sun);
    const eng_light lamp = { { 0, 4, 20 }, 15, { 20, 10, 4 }, 0 };
    eng_lights_set(&lamp, 1);
}

static void on_update(void *user, const eng_frame *f) {
    (void)user;
    static int frame;
    const int shot = frame / SETTLE;
    if (shot == PRESETS * POSES) { eng_quit(); return; }
    if (frame % SETTLE == 0) {
        eng_gfx_set(&presets[shot / POSES]);
        eng_camera_set(&poses[shot % POSES]);
        eng_gfx_reset_history();
        eng_env_get()->rain = shot % 3 == 1;
        eng_env_get()->wetness = shot % 3 == 1;
    }
    static eng_sprite sprites[64];
    for (int i = 0; i < 64; i++)
        sprites[i] = (eng_sprite){ { (float)(i % 8) - 4, 2 + (float)(i / 8) * 0.5f, 25 }, 0.4f, { 0, 1, 0 }, 0, 0x80a0a0a0, i % 5 == 1 ? 4 : 0, (uint32_t)i % 5, 0 };
    eng_sprites_set(sprites, 64);
    static const eng_line lines[2] = { { { -5, 1, 25 }, 0xff0000ff, { 5, 5, 25 }, 0.05f }, { { -5, 5, 25 }, 0xff00ff00, { 5, 1, 25 }, 0.05f } };
    eng_lines_set(lines, 2);
    static const eng_quad quads[] = {
        { 20, 20, 320, 120, 0, 0, 1, 1, 0xc0302010, 0xc0604020, 0, ENG_QUAD_BOX, 10, 2, 0, 0 },
        { 30, 30, 110, 110, 0, 0, 1, 1, 0xffffffff, 0xffffffff, 0, ENG_QUAD_IMAGE | 1 << 8, 0, 0, 0, 0 },
        { 120, 30, 200, 110, 0, 0, 1, 1, 0xff40c0ff, 0xff40c0ff, 0, ENG_QUAD_ARC, 0, 8, 0, 4 },
        { 210, 30, 310, 110, 0, 0, 1, 1, 0xff40ff40, 0xff40ff40, 0, ENG_QUAD_LINE, 0, 3, 0, 0 },
        { 330, 30, 530, 230, -200, -200, 200, 200, 0xffffffff, 0xffffffff, 0, ENG_QUAD_TERRAIN, 0, 0, 0, 0 },
    };
    eng_quads_set(quads, 5);
    const float bend = sinf((float)f->time);
    const float bones[24] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, bend, 0, 1, 0, 0, 0, 0, 1, 0 };
    eng_skin_pose(&skinned, 1, bones, 2);
    eng_skin_pose(&clothes, 1, 0, 0);                            /* the same bones */
    if (frame % SETTLE == SETTLE - 1) {
        if (shot % POSES == 0 && (!eng_seen(figure, 2) || eng_seen(figure + 2, 1))) { printf("shot %d: eng_seen is wrong\n", shot); unseen_wrong = 1; }
        static char path[512];
        snprintf(path, sizeof path, "%s/fx%02d.ppm", dir, shot);
        eng_screenshot(path);
        eng_pass_time t[16];
        const uint32_t n = eng_pass_times(t, 16);
        printf("shot %2d:", shot);
        for (uint32_t i = 0; i < n; i++) printf(" %.8s %.2f", t[i].name, (double)t[i].ms);
        printf("\n");
    }
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_fx <pak> <output dir> [--validate]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    const eng_desc desc = {
        .title = "engine-asm fx test", .width = 1280, .height = 720,
        .flags = ENG_FX | ENG_HEADLESS | (argc > 3 && !strcmp(argv[3], "--validate") ? ENG_VALIDATION : 0),
        .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc) || unseen_wrong;
    printf("fx test: %s\n", rc ? "FAIL" : "ok");
    return rc;
}
