/* Particles, beams and flashes. Purely cosmetic, uses its own random numbers. */
#include "app/app.h"
#include <stdlib.h>

enum { MAX_PARTICLES = 6000, MAX_BEAMS = 128, MAX_FLASHES = 32 };
typedef struct particle { vec3 pos, vel; float life, age, size, grow, gravity, drag, rot, spin, glow, stretch; u32 color; u8 kind; } particle;
typedef struct beam { vec3 a, b; u32 color; float width, life, age; } beam;
typedef struct flash { vec3 pos; float radius, rgb[3], life, age; } flash;

static particle parts[MAX_PARTICLES]; static int part_count;
static beam beams[MAX_BEAMS]; static int beam_count;
static flash flashes[MAX_FLASHES]; static int flash_count;
static rng rnd = { 0x1234567 };
static eng_sprite sprites[ENG_MAX_SPRITES];
static eng_line lines[ENG_MAX_LINES]; static u32 line_count;
enum { SMOKE, SPARK, CHIP, RING, FLAME };

static float R(float lo, float hi) { return rng_range(&rnd, lo, hi); }
static vec3 sphere(void) { return v3_norm(v3(R(-1, 1), R(-1, 1), R(-1, 1))); }
static particle *add(vec3 pos, vec3 vel, float life, float size, u8 kind, u32 color) {
    static particle spare;
    if (part_count == MAX_PARTICLES) return &spare;
    particle *p = &parts[part_count++];
    *p = (particle){ .pos = pos, .vel = vel, .life = life, .size = size, .kind = kind, .color = color, .rot = R(0, 6.28f), .spin = R(-1, 1), .drag = 0.5f };
    return p;
}
static int number(float n) { n *= set.particles; return (int)n + (R(0, 1) < n - floorf(n)); }

void fx_reset(void) { part_count = beam_count = flash_count = 0; }

void fx_flash(vec3 pos, float radius, const float rgb[3], float seconds) {
    if (flash_count == MAX_FLASHES) return;
    flashes[flash_count++] = (flash){ pos, radius, { rgb[0], rgb[1], rgb[2] }, seconds, 0 };
}
void fx_beam(vec3 a, vec3 b, u32 color, float width, float seconds) {
    if (beam_count < MAX_BEAMS) beams[beam_count++] = (beam){ a, b, color, width, seconds, 0 };
}

void fx_burst(burst kind, vec3 pos, vec3 n, float much, u32 color) {
    #define EACH(count) for (int i_ = number((count) * much); i_ > 0; i_--)
    switch (kind) {
    case BURST_CHIPS:
        EACH(12) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(0.5f, 2)), n, R(1, 3)), R(0.4f, 0.9f), R(0.012f, 0.04f), CHIP, color); p->gravity = 9.8f; p->spin = R(-9, 9); }
        EACH(4) { particle *p = add(pos, v3_mad(v3_mul(sphere(), 0.3f), n, 0.6f), R(0.6f, 1.2f), 0.12f, SMOKE, (color & 0xffffff) | 0x38000000); p->grow = 0.4f; p->drag = 2; }
        break;
    case BURST_SPARKS:
        EACH(14) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(1, 4)), n, R(1, 4)), R(0.15f, 0.5f), R(0.006f, 0.014f), SPARK, color); p->gravity = 7; p->glow = 14; p->stretch = 0.03f; }
        break;
    case BURST_DUST:
        EACH(8) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(0.3f, 1.2f)), n, 0.7f), R(0.9f, 2.4f), R(0.15f, 0.45f), SMOKE, color); p->grow = 0.6f; p->drag = 1.8f; }
        break;
    case BURST_BLOOD:
        EACH(10) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(0.5f, 2)), n, R(0.5f, 2)), R(0.3f, 0.7f), R(0.015f, 0.035f), CHIP, 0xff10106a); p->gravity = 9.8f; }
        EACH(3) { particle *p = add(pos, v3_mul(sphere(), 0.4f), 0.5f, 0.1f, SMOKE, 0x6018187a); p->grow = 0.5f; }
        break;
    case BURST_SMOKE:
        EACH(10) { particle *p = add(pos, v3_add(v3_mul(sphere(), 0.7f), v3(0, 0.6f, 0)), R(1.5f, 3.5f), R(0.2f, 0.5f), SMOKE, color); p->grow = 0.7f; p->drag = 1.2f; }
        break;
    case BURST_FIRE:
        EACH(10) { particle *p = add(pos, v3_add(v3_mul(sphere(), 1.1f), v3(0, 1.2f, 0)), R(0.3f, 0.8f), R(0.12f, 0.3f), FLAME, 0xff3070ff); p->glow = 9; p->drag = 1.5f; }
        break;
    case BURST_EXPLOSION: {
        EACH(26) { particle *p = add(pos, v3_mul(sphere(), R(2, 7)), R(0.25f, 0.7f), R(0.4f, 1.1f), FLAME, 0xff3080ff); p->glow = 22; p->drag = 4; p->grow = 1.5f; }
        EACH(20) { particle *p = add(pos, v3_add(v3_mul(sphere(), R(1, 4)), v3(0, 1.5f, 0)), R(2, 5), R(0.6f, 1.4f), SMOKE, 0xb0282828); p->grow = 0.9f; p->drag = 1.6f; }
        EACH(40) { particle *p = add(pos, v3_mul(v3_add(sphere(), v3(0, 0.6f, 0)), R(4, 13)), R(0.5f, 1.4f), R(0.012f, 0.03f), SPARK, 0xff50a0ff); p->gravity = 9.8f; p->glow = 18; p->stretch = 0.03f; }
        add(pos, v3(0, 0, 0), 0.35f, 0.5f, RING, 0x80c0d0ff)->grow = 26;
        const float c[3] = { 60, 32, 12 };
        fx_flash(pos, 24, c, 0.3f);
        break; }
    case BURST_SPLASH:
        EACH(20) { particle *p = add(pos, v3(R(-1.5f, 1.5f), R(1, 4), R(-1.5f, 1.5f)), R(0.4f, 0.9f), R(0.015f, 0.05f), CHIP, 0xa0e0d8c8); p->gravity = 9.8f; }
        add(pos, v3(0, 0, 0), 0.9f, 0.2f, RING, 0x60e0e0d8)->grow = 2;
        break;
    case BURST_ENERGY:
        EACH(16) { particle *p = add(pos, v3_mul(sphere(), R(1, 5)), R(0.2f, 0.5f), R(0.01f, 0.03f), SPARK, color); p->glow = 20; p->drag = 3; }
        break;
    case BURST_LEAVES:
        EACH(16) { particle *p = add(v3_add(pos, v3(R(-1.5f, 1.5f), R(1, 4), R(-1.5f, 1.5f))), v3(R(-0.6f, 0.6f), -0.4f, R(-0.6f, 0.6f)), R(1.5f, 3), R(0.03f, 0.07f), CHIP, color); p->gravity = 0.5f; p->drag = 1; p->spin = R(-4, 4); }
        break;
    }
}

void fx_fire(vec3 pos, float size, float dt) {
    for (int i = number(26 * dt); i > 0; i--) {
        particle *p = add(v3_add(pos, v3(R(-0.2f, 0.2f) * size, R(0, 0.1f), R(-0.2f, 0.2f) * size)), v3(R(-0.1f, 0.1f), R(0.7f, 1.5f), R(-0.1f, 0.1f)), R(0.35f, 0.8f), R(0.1f, 0.24f) * size, FLAME, 0xff3a7cff);
        p->glow = 8; p->grow = -0.12f * size;
    }
    for (int i = number(5 * dt); i > 0; i--) {
        particle *p = add(v3_add(pos, v3(0, 0.3f, 0)), v3(R(-0.4f, 0.4f), R(1.2f, 2.6f), R(-0.4f, 0.4f)), R(0.8f, 2), 0.009f, SPARK, 0xff4aa0ff);
        p->glow = 16; p->gravity = -0.4f; p->stretch = 0.02f;
    }
    fx_smoke(v3_add(pos, v3(0, 0.7f * size, 0)), 0.7f * size, dt * 0.6f, 0x40404448);
}
/* A burning head in the hand: small tongues that lag behind when it moves */
void fx_torch(vec3 pos, vec3 vel, float size, float dt) {
    pos.y -= 0.05f * size;
    for (int i = (int)(210 * dt + R(0, 1)); i > 0; i--) {
        const int core = i % 3 == 0;
        const vec3 from = v3_mad(v3_add(pos, v3_mul(sphere(), (core ? 0.03f : 0.06f) * size)), vel, -dt * R(0, 1));
        particle *p = add(from, v3_mad(v3(R(-0.05f, 0.05f), R(0.5f, core ? 0.8f : 1.15f) * size, R(-0.05f, 0.05f)), vel, 0.82f),
            R(0.10f, core ? 0.24f : 0.38f), (core ? R(0.03f, 0.05f) : R(0.035f, 0.07f)) * size, FLAME, core ? 0xff70c0ff : 0xff2a68ff);
        p->glow = core ? 9 : 5.5f; p->grow = -0.12f * size; p->drag = 0.6f; p->stretch = 0.05f;
    }
    for (int i = number(3 * dt); i > 0; i--) {
        particle *p = add(pos, v3_mad(v3(R(-0.25f, 0.25f), R(0.5f, 1.3f), R(-0.25f, 0.25f)), vel, 0.6f), R(0.4f, 1.1f), 0.004f * size, SPARK, 0xff4aa0ff);
        p->glow = 14; p->gravity = -0.3f; p->stretch = 0.02f;
    }
    for (int i = number(5 * dt); i > 0; i--) {
        particle *p = add(v3_add(pos, v3(0, 0.3f * size, 0)), v3_mad(v3(R(-0.08f, 0.08f), R(0.4f, 0.8f), R(-0.08f, 0.08f)), vel, 0.4f), R(0.8f, 1.8f), 0.05f * size, SMOKE, 0x1c383c40);
        p->grow = 0.16f; p->drag = 0.5f; p->gravity = -0.15f;
    }
}
void fx_smoke(vec3 pos, float size, float dt, u32 color) {
    for (int i = number(7 * dt); i > 0; i--) {
        particle *p = add(pos, v3(R(-0.15f, 0.15f), R(0.6f, 1.2f), R(-0.15f, 0.15f)), R(2.5f, 5), R(0.12f, 0.25f) * size, SMOKE, color);
        p->grow = 0.38f * size; p->drag = 0.25f; p->gravity = -0.12f;
    }
}

void scene_line(vec3 a, vec3 b, u32 color, float width) {
    if (line_count < ENG_MAX_LINES) lines[line_count++] = (eng_line){ { a.x, a.y, a.z }, color, { b.x, b.y, b.z }, width };
}

typedef struct sort_key { float d; u32 i; } sort_key;
static int by_distance(const void *a, const void *b) {
    const float x = ((const sort_key *)a)->d, y = ((const sort_key *)b)->d;
    return x < y ? 1 : x > y ? -1 : 0;
}

void fx_frame(vec3 eye, vec3 wind, float dt) {
    static sort_key order[MAX_PARTICLES];
    for (int i = 0; i < part_count;) {
        particle *p = &parts[i];
        p->age += dt;
        if (p->age >= p->life || p->size <= 0) { *p = parts[--part_count]; continue; }
        const float slow = expf(-p->drag * dt);
        if (p->kind == SMOKE) p->vel = v3_mad(p->vel, wind, dt * 0.5f);
        p->vel = v3_mul(p->vel, slow);
        p->vel.y -= p->gravity * dt;
        p->pos = v3_mad(p->pos, p->vel, dt);
        p->size += p->grow * dt;
        p->rot += p->spin * dt;
        i++;
    }
    for (int i = 0; i < part_count; i++) { const vec3 d = v3_sub(parts[i].pos, eye); order[i] = (sort_key){ v3_dot(d, d), (u32)i }; }
    qsort(order, (size_t)part_count, sizeof *order, by_distance);
    for (int i = 0; i < part_count; i++) {
        const particle *p = &parts[order[i].i];
        const float t = p->age / p->life;
        const float a = p->kind == SMOKE ? smoothf(0, 0.15f, t) * (1 - t) : p->kind == CHIP ? 1 - smoothf(0.8f, 1, t) : 1 - t * t;
        sprites[i] = (eng_sprite){ { p->pos.x, p->pos.y, p->pos.z }, p->size, { p->vel.x, p->vel.y, p->vel.z }, p->rot,
            (p->color & 0xffffff) | (u32)((float)(p->color >> 24) * a) << 24, p->glow * (1 - t), p->kind, p->stretch };
    }
    eng_sprites_set(sprites, (u32)part_count);
    for (int i = 0; i < beam_count;) {
        beam *b = &beams[i];
        b->age += dt;
        if (b->age >= b->life) { *b = beams[--beam_count]; continue; }
        const float a = 1 - b->age / b->life;
        scene_line(b->a, b->b, (b->color & 0xffffff) | (u32)((float)(b->color >> 24) * a) << 24, b->width * a);
        i++;
    }
    for (int i = 0; i < flash_count;) { flashes[i].age += dt; if (flashes[i].age >= flashes[i].life) flashes[i] = flashes[--flash_count]; else i++; }
    eng_lines_set(lines, line_count);
    line_count = 0;
}

int fx_lights(eng_light *out, int max) {
    const int n = mini(flash_count, max);
    for (int i = 0; i < n; i++) {
        const flash *f = &flashes[i];
        const float k = 1 - f->age / f->life;
        out[i] = (eng_light){ { f->pos.x, f->pos.y, f->pos.z }, f->radius, { f->rgb[0] * k, f->rgb[1] * k, f->rgb[2] * k }, 0 };
    }
    return n;
}
