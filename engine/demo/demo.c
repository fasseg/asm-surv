/* The demo again in C, on the same public API. Draws exactly what demo.asm draws.
 * Options: --scene FILE, --stress N, --lights N, --shot FILE, --frames N, --validate, --vsync, --headless
 * --size W H, and --fx N [--sun AZIMUTH ELEVATION in degrees] for the ENG_FX renderer under a clear sky, N: 0 high,
 * 1 medium, 2 the cheapest, 3 everything. What only ENG_FX draws, skin for one, is looked at this way.
 * --debug N: the sum of ENG_DEBUG_ flags (4 the finest level everywhere, 8 no shadows), to tell what a mark is.
 * --view N with --fx: eng_gfx's debug_view (1 ao, 2 normals, 4 roughness, 6 depth, 8 indoor light).
 * --indoor N with --fx: eng_gfx's indoor in place of the preset's. 0 for anything shown larger than life: a pak's
 * mesh of 0.75 m and more is a wall to the indoor light, a head enlarged 18 times too, and gets black marks from it.
 * Keys: WASD move, Q/E down/up, Shift faster, M mouse look, F fullscreen, O overlay, Esc quits */
#include "engine.h"
#include <math.h>
#include <string.h>

enum { KEY_ESC = 1, KEY_Q = 16, KEY_W, KEY_E, KEY_O = 24, KEY_A = 30, KEY_S, KEY_D, KEY_F, KEY_SHIFT = 42, KEY_M = 50 };
enum { SHOT_FRAME = 30, MAX_LIGHTS = 256 };

static const char *scene_path = "build/assets/demo.pak", *shot_path;
static uint64_t stress, first_extra, light_count = 64;
static eng_camera camera = { { 0, 3, 14 }, 0, 0, 1.1f, 0.05f };
static eng_light lights[MAX_LIGHTS];
static float light_base[MAX_LIGHTS];
static float spin_time;
static int fullscreen, captured, overlay, fx = -1;
static uint32_t debug, view, indoor = 3;
static float sun[2] = { 45, 55 };
static const eng_gfx presets[4] = {    /* those of tests/test_fx.c */
    { 1, 1, 2048, 120, 2, 1, 1, 1, 2, 2, 12, 40, 1, 0.3f, 0, 0, 2, 0, 1, 0, 2, 0 },
    { 0.6f, 1, 2048, 120, 1, 1, 1, 1, 1, 1, 8, 30, 1, 0.5f, 0.5f, 0, 1, 0, 1, 0, 1, 0 },
    { 0.5f, 0, 1024, 60, 0, 0, 0, 0, 0, 0, 0, 0, 0.5f, 0, 0, 1, 0, 1, 1, 0, 1, 0 },
    { 1, 1, 4096, 200, 3, 2, 1, 1, 2, 2, 20, 60, 1, 0.3f, 1, 0, 3, 0, 1, 0, 2, 0 },
};

static float rnd(void) {
    static uint32_t seed = 0x2545f491;
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    const union { uint32_t u; float f; } bits = { .u = seed >> 9 | 0x3f800000 };
    return bits.f - 1.0f;
}

/* Turn the --stress instances about y, each with its own phase */
static void spin_job(void *ctx, uint64_t begin, uint64_t end, uint32_t worker) {
    (void)ctx; (void)worker;
    eng_scene *s = eng_scene_get();
    float angle[64];
    while (begin < end) {
        const uint64_t n = end - begin < 64 ? end - begin : 64;
        for (uint64_t i = 0; i < n; i++) angle[i] = fmaf((float)((begin + i) & 1023), 0.37f, spin_time);
        eng_sincos(angle, s->qy + first_extra + begin, s->qw + first_extra + begin, n);
        begin += n;
    }
}

static void scatter(eng_scene *s) {
    const uint32_t others = s->mesh_count > 1 ? s->mesh_count - 1 : 1;
    for (uint64_t n = 0; n < stress; n++) {
        const uint64_t i = s->count++;
        s->px[i] = rnd() * 200.0f + -100.0f;
        s->py[i] = rnd() * 12.0f + 0.5f;
        s->pz[i] = rnd() * 200.0f + -100.0f;
        s->scale[i] = rnd() * 0.4f + 0.1f;
        s->qx[i] = s->qz[i] = 0;
        const uint32_t mesh = (uint32_t)i % others + 1; /* every mesh but the first, the ground */
        s->mesh[i] = mesh < s->mesh_count ? mesh : 0;
    }
    eng_parallel_for(spin_job, 0, stress, 1024);
    eng_scene_changed();
}

static void place_lights(const eng_scene *s) {
    const float x = fmaxf(s->bounds_min[0], -20), z = fmaxf(s->bounds_min[2], -20);
    const float w = fminf(s->bounds_max[0], 20) - x, d = fminf(s->bounds_max[2], 20) - z;
    for (uint64_t i = 0; i < light_count; i++) {
        eng_light *l = &lights[i];
        l->pos[0] = fmaf(rnd(), w, x);
        light_base[i] = fmaf(rnd(), 4.0f, 0.5f) + s->bounds_min[1];
        l->pos[2] = fmaf(rnd(), d, z);
        l->radius = 6;
        for (int c = 0; c < 3; c++) {
            const float r = rnd();
            l->color[c] = r * r * 6.0f + 0.5f;
        }
    }
}

static void move_lights(float time) {
    float angle[MAX_LIGHTS], sine[MAX_LIGHTS], cosine[MAX_LIGHTS];
    for (int i = 0; i < MAX_LIGHTS; i++) angle[i] = (float)i + time;
    eng_sincos(angle, sine, cosine, MAX_LIGHTS);
    for (int i = 0; i < MAX_LIGHTS; i++) lights[i].pos[1] = sine[i] * 0.4f + light_base[i];
    eng_lights_set(lights, (uint32_t)light_count);
}

static void on_init(void *user) {
    (void)user;
    if (eng_scene_load(scene_path, stress)) eng_panic("cannot load the scene. Build one with: make assets");
    eng_scene *s = eng_scene_get();
    first_extra = s->count;
    if (stress) scatter(s);
    place_lights(s);
    eng_camera_set(&camera);
    eng_debug_set(debug);
    if (fx < 0) return;
    const float turn = sun[0] * 0.017453292f, rise = sun[1] * 0.017453292f;
    eng_env *e = eng_env_get();
    *e = (eng_env){
        .sun_color = { 17, 15.5f, 13.5f }, .ambient = 1, .fog_color = { 0.6f, 0.65f, 0.7f }, .fog_density = 0.0015f, .fog_falloff = 0.03f,
        .water_level = -1000, .exposure = 1, .saturation = 1, .tint = { 1, 1, 1 },
        .sky_sun = { sinf(turn) * cosf(rise), sinf(rise), cosf(turn) * cosf(rise) },
    };
    eng_sun_set(e->sky_sun);
    eng_gfx gfx = presets[fx];
    gfx.debug_view = view;
    if (indoor < 3) gfx.indoor = indoor;
    eng_gfx_set(&gfx);
}

static void fly(const eng_input *in, float dt) {
    if (captured) {
        camera.yaw -= in->mouse_dx * 0.002f;
        camera.pitch = fmaxf(fminf(camera.pitch - in->mouse_dy * 0.002f, 1.55f), -1.55f);
    }
    float s[2], c[2]; /* yaw, pitch */
    eng_sincos(&camera.yaw, s, c, 2);
#define DOWN(key) ((float)(in->keys_down[0] >> (key) & 1))
    const float step = dt * 4.0f * (DOWN(KEY_SHIFT) ? 5.0f : 1.0f);
    const float right = (DOWN(KEY_D) - DOWN(KEY_A)) * step;
    const float up = (DOWN(KEY_E) - DOWN(KEY_Q)) * step;
    const float forward = (DOWN(KEY_W) - DOWN(KEY_S)) * step;
    camera.pos[0] += right * c[0] - forward * c[1] * s[0];
    camera.pos[1] += up + forward * s[1];
    camera.pos[2] -= right * s[0] + forward * c[1] * c[0];
}

static void on_update(void *user, const eng_frame *f) {
    (void)user;
    const eng_input *in = eng_input_get();
#define PRESSED(key) (in->keys_pressed[0] >> (key) & 1)
    if (PRESSED(KEY_ESC)) eng_quit();
    if (PRESSED(KEY_F)) eng_fullscreen(fullscreen ^= 1);
    if (PRESSED(KEY_M)) eng_mouse_capture(captured ^= 1);
    if (PRESSED(KEY_O)) eng_overlay(overlay ^= 1);
    fly(in, f->dt);
    eng_camera_set(&camera);
    const float time = shot_path ? (float)f->index * 0.016666668f : (float)f->time;
    move_lights(time);
    if (stress) {
        spin_time = time;
        eng_parallel_for(spin_job, 0, stress, 1024);
        eng_scene_moved();
    }
    if (shot_path && f->index == SHOT_FRAME) eng_screenshot(shot_path);
    if (shot_path && f->index > SHOT_FRAME) eng_quit();
}

int main(int argc, char **argv) {
    eng_desc desc = { .title = "engine-asm demo (C)", .width = 1280, .height = 720, .init = on_init, .update = on_update };
    for (int i = 1; i < argc; i++) {
        const char *value = i + 1 < argc ? argv[i + 1] : 0;
        if (!strcmp(argv[i], "--validate")) { desc.flags |= ENG_VALIDATION; continue; }
        if (!strcmp(argv[i], "--vsync")) { desc.flags |= ENG_VSYNC; continue; }
        if (!strcmp(argv[i], "--headless")) { desc.flags |= ENG_HEADLESS; continue; }
        if (value && !strcmp(argv[i], "--scene")) scene_path = value;
        else if (value && !strcmp(argv[i], "--shot")) shot_path = value;
        else if (value && !strcmp(argv[i], "--stress")) stress = eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--lights")) light_count = eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--frames")) desc.max_frames = eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--debug")) debug = (uint32_t)eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--view")) view = (uint32_t)eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--indoor")) indoor = (uint32_t)eng_parse_u64(value);
        else if (value && !strcmp(argv[i], "--fx") && (fx = (int)eng_parse_u64(value)) < 4) desc.flags |= ENG_FX;
        else if (i + 2 < argc && !strcmp(argv[i], "--size")) { desc.width = (uint32_t)eng_parse_u64(value); desc.height = (uint32_t)eng_parse_u64(argv[++i + 1]); }
        else if (i + 2 < argc && !strcmp(argv[i], "--sun")) { sun[0] = (float)eng_parse_u64(value); sun[1] = (float)eng_parse_u64(argv[++i + 1]); }
        else eng_panic("usage: demo_c [--scene FILE] [--stress N] [--lights N] [--shot FILE] [--frames N] [--debug FLAGS] [--view N] [--indoor 0..2] [--validate] [--vsync] [--headless] [--size W H] [--fx 0..3 [--sun AZIMUTH ELEVATION]]");
        i++;
    }
    if (light_count > MAX_LIGHTS) eng_panic("demo_c: at most 256 lights");
    return eng_run(&desc);
}
