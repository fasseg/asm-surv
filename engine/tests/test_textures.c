/* Texture detail and the count of GPU memory. Loads the textures of a pak at every detail in turn, in place.
 * The pak must have unused textures above 512 and draw only with smaller ones: then memory shrinks
 * and comes back while the picture stays as it was.
 * With --tight the device is declared too small for the textures as they are: smaller ones must be loaded.
 * With --full it is too small for anything, which must end the program with the reason. */
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WAIT = 3, STEPS = 5 };
static const char *pak, *dir;
static int failures, full, tight;
static eng_gpu_memory seen[STEPS];
typedef struct { unsigned w, h; unsigned char *rgb; } image;
static image shots[STEPS];

static void all_whole(const void *extra, uint64_t extra_size, uint8_t *whole, uint32_t count) {
    (void)extra; (void)extra_size;
    memset(whole, 1, count);
}

static void check(int ok, const char *what) {
    if (ok) return;
    printf("textures: FAIL: %s\n", what);
    failures++;
}

static void on_init(void *user) {
    (void)user;
    if (full) eng_gpu_memory_limit(60u << 20);
    if (tight) eng_gpu_memory_limit(160u << 20);
    if (eng_scene_load(pak, 0)) eng_panic("test_textures: cannot load the pak");
    if (tight) {
        eng_gpu_memory m;
        eng_gpu_memory_get(&m);
        check(m.budget == 160u << 20 && m.usage == m.textures + m.meshes + m.targets + m.shadows + m.buffers, "the limit is not what is reported");
        check(m.textures && m.textures < 64u << 20, "textures were not cut down to fit");
    }
    eng_camera_set(&(eng_camera){ { 0, 3, 14 }, 0, 0, 1.1f, 0.05f });
}

static void load(image *im, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fscanf(f, "P6 %u %u 255", &im->w, &im->h) != 2) eng_panic("test_textures: bad screenshot");
    fgetc(f);
    const size_t size = (size_t)im->w * im->h * 3;
    im->rgb = malloc(size);
    if (!im->rgb || fread(im->rgb, 1, size, f) != size) eng_panic("test_textures: short screenshot");
    fclose(f);
}

static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    static int frame;
    static char path[512];
    if (tight) { eng_quit(); return; }
    const int step = frame / WAIT, at = frame % WAIT;
    snprintf(path, sizeof path, "%s/textures.ppm", dir);
    if (at == 0 && step > 0) load(&shots[step - 1], path);
    if (step == STEPS) {
        for (int i = 0; i < STEPS; i++) {
            const eng_gpu_memory *m = &seen[i];
            printf("step %d: textures %llu meshes %llu targets %llu shadows %llu buffers %llu KiB\n", i, (unsigned long long)m->textures >> 10,
                (unsigned long long)m->meshes >> 10, (unsigned long long)m->targets >> 10, (unsigned long long)m->shadows >> 10, (unsigned long long)m->buffers >> 10);
            check(m->meshes == seen[0].meshes && m->targets == seen[0].targets && m->shadows == seen[0].shadows && m->buffers == seen[0].buffers,
                "loading textures changed other memory");
            check(shots[i].w == shots[0].w && shots[i].h == shots[0].h && !memcmp(shots[i].rgb, shots[0].rgb, (size_t)shots[0].w * shots[0].h * 3),
                "the picture changed with the detail");
        }
        check(seen[0].textures && seen[0].meshes && seen[0].targets && seen[0].shadows && seen[0].buffers, "a kind of memory counts as nothing");
        check(seen[1].textures < seen[0].textures, "skipping a mip saved nothing");
        check(seen[2].textures < seen[1].textures, "skipping two mips saved no more than one");
        check(seen[2].textures > seen[0].textures / 64, "more than two mips were skipped");
        check(seen[3].textures == seen[0].textures, "textures marked whole were cut down");
        check(seen[4].textures == seen[0].textures, "full detail did not come back");
        check(seen[0].usage <= seen[0].budget || !seen[0].budget, "more in use than the budget before anything was done");
        eng_quit();
        return;
    }
    if (at == 0) {
        if (step == 1) eng_texture_detail(1, 0);
        if (step == 2) eng_texture_detail(2, 0);
        if (step == 3) eng_texture_detail(1, all_whole);
        if (step == 4) eng_texture_detail(0, 0);
        eng_gpu_memory_get(&seen[step]);
    }
    if (at == WAIT - 2) eng_screenshot(path);
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_textures <pak> <output dir> [--tight | --full]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    full = argc > 3 && !strcmp(argv[3], "--full");
    tight = argc > 3 && !strcmp(argv[3], "--tight");
    const eng_desc desc = {
        .title = "engine-asm texture test", .width = 1280, .height = 720,
        .flags = ENG_VALIDATION | ENG_HEADLESS, .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc);
    printf("texture detail: %s\n", rc || failures ? "FAIL" : "ok");
    return rc || failures;
}
