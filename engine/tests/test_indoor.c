/* Indoor light: a room of six cubes far above the ground must be dim inside, not black: no wall is tight. It
 * must get clearly more light when one of them is taken away, and be as dim as before soon after it is put back.
 * Read off the debug view that shows that light alone. */
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CUBE = 2, SETTLE = 90, DIM = 30, MORE = 25, SAME = 20 };   /* frames given to follow a change, 8 bit levels */
static const char *pak, *dir;
static uint64_t first;
static int seen[3], failed;

static void wall(eng_scene *s, int i, uint32_t mesh) {
    const uint64_t k = first + (uint64_t)i;
    const float d = i & 1 ? -6.f : 6.f;
    s->px[k] = i / 2 == 0 ? d : 0; s->py[k] = 60 + (i / 2 == 1 ? d : 0); s->pz[k] = i / 2 == 2 ? d : 0;
    s->qx[k] = s->qy[k] = s->qz[k] = 0; s->qw[k] = 1; s->scale[k] = 8; s->mesh[k] = mesh; s->tint[k] = 0x80ffffff;
}

static void on_init(void *user) {
    (void)user;
    if (eng_scene_load(pak, 64)) eng_panic("test_indoor: cannot load the pak");
    eng_scene *s = eng_scene_get();
    first = s->count;
    for (int i = 0; i < 6; i++) wall(s, i, CUBE);
    s->count += 6;
    eng_scene_touch(first, 6, 0);
    eng_env *e = eng_env_get();
    *e = (eng_env){ .sun_color = { 17, 15.5f, 13.5f }, .ambient = 1, .cloud_cover = 0.3f, .exposure = 1, .saturation = 1,
                    .tint = { 1, 1, 1 }, .sky_sun = { 0.4f, 0.8f, 0.4f }, .water_level = -100 };
    eng_sun_set(e->sky_sun);
    eng_gfx_set(&(eng_gfx){ 1, 1, 2048, 120, 2, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 8, 2, 0 });
    eng_camera_set(&(eng_camera){ { 0, 60, 0 }, 0, 0, 1.1f, 0.05f });
}

/* The middle of a picture: the wall opposite the one that goes */
static int middle(int shot) {
    char path[512];
    unsigned w, h, top = 0;
    snprintf(path, sizeof path, "%s/indoor%d.ppm", dir, shot);
    FILE *f = fopen(path, "rb");
    if (!f || fscanf(f, "P6 %u %u 255", &w, &h) != 2 || fgetc(f) < 0 || fseek(f, (long)((h / 2 * w + w / 2) * 3), SEEK_CUR)) return -1;
    for (int i = 0; i < 3; i++) { const int c = fgetc(f); if (c > (int)top) top = (unsigned)c; }
    fclose(f);
    return (int)top;
}

static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    static int frame;
    const int shot = frame / SETTLE, at = frame % SETTLE;
    if (at == SETTLE - 4 && shot < 3) {
        static char path[512];
        snprintf(path, sizeof path, "%s/indoor%d.ppm", dir, shot);
        eng_screenshot(path);
    }
    if (at == SETTLE - 1 && shot < 3) {
        seen[shot] = middle(shot);
        if (shot == 2) {
            printf("indoor light: closed %d, open %d, closed again %d\n", seen[0], seen[1], seen[2]);
            failed = seen[0] < DIM || seen[1] < seen[0] + MORE || seen[2] < DIM || abs(seen[2] - seen[0]) > SAME;
            eng_quit();
            return;
        }
        wall(eng_scene_get(), 4, shot == 0 ? ENG_NO_MESH : CUBE);    /* the one behind the camera */
        eng_scene_touch(first + 4, 1, 0);
    }
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_indoor <pak> <output dir> [--validate]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    const eng_desc desc = {
        .title = "engine-asm indoor light test", .width = 640, .height = 360,
        .flags = ENG_FX | ENG_HEADLESS | (argc > 3 && !strcmp(argv[3], "--validate") ? ENG_VALIDATION : 0),
        .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc) || failed;
    printf("indoor light test: %s\n", rc ? "FAIL" : "ok");
    return rc;
}
