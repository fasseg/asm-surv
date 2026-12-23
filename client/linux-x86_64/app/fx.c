/* Particles, streaks and flashes. Purely cosmetic, uses its own random numbers. */
#include "app/app.h"
#include "app/xform.h"
#include <stdlib.h>

enum { MAX_PARTICLES = 6000, MAX_STREAKS = 320, MAX_FLASHES = 32, STREAK_PARTS = 14 };
typedef struct particle { vec3 pos, vel; float life, age, size, grow, gravity, drag, rot, spin, glow, stretch; u32 color; u8 kind, once, own, trail; } particle;
typedef struct streak { vec3 a, b; u32 color; float width, glow, speed, life, age; } streak;
typedef struct flash { vec3 pos; float radius, rgb[3], life, age; } flash;

static particle parts[MAX_PARTICLES]; static int part_count;
static streak streaks[MAX_STREAKS]; static int streak_count;
static flash flashes[MAX_FLASHES]; static int flash_count;
static rng rnd = { 0x1234567 };
static eng_sprite sprites[ENG_MAX_SPRITES];
static eng_line lines[ENG_MAX_LINES]; static u32 line_count;
enum { SMOKE, SPARK, CHIP, RING, FLAME, DROP };            /* the engine's kinds: DROP is round and soft, CHIP angular */
static vec3 eye_at;
static float day = 1, open_sky = 1;                         /* 0..1. What is bright enough for noon blinds at night or in a dark room */

/* What is new is shown at least once, however long the frame took: a flash must not be over before it was drawn */
static float aged(float age, float dt) { return age + (age > 0 ? dt : minf(dt, 0.016f)); }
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

/* How much of a small effect is worth showing: less far away, and less of each when there are many at once */
static float worth(vec3 pos) { return clampf(1.4f - v3_dist(pos, eye_at) / 60, 0.2f, 1) * clampf((float)(4500 - part_count) / 2500, 0, 1); }
/* The least half width that several rays of a picture hit: anything thinner is lost between two frames */
static float seen(vec3 pos) { return v3_dist(pos, eye_at) * 0.004f; }
static float glare(float glow) { return glow * lerpf(0.4f, 1, day); }
static vec3 cone(vec3 dir, float wide) { return v3_norm(v3_mad(dir, sphere(), wide)); }
static u32 fade(u32 color, float alpha) { return (color & 0xffffff) | (u32)((float)(color >> 24) * clampf(alpha, 0, 1)) << 24; }
static u32 shade(u32 color, float k) {
    u32 out = color & 0xff000000;
    for (int i = 0; i < 24; i += 8) out |= (u32)clampf((float)(color >> i & 255) * k, 0, 255) << i;
    return out;
}

static u32 hot(u32 color) { return color | (color >> 1 & 0x7f7f7f) | 0x808080; }

/* The fire at one's own barrel goes with it: the hands jump with the shot, and the eye may turn */
/* The first metres of a jet of fire, from the nozzle to where fx_jet has its clouds: a cone without a gap, made anew every frame */
enum { MAX_ROOTS = 16, ROOT_PARTS = 48 };
typedef struct root { vec3 at, dir; float size, left; } root;
static root roots[MAX_ROOTS];
static vec3 own_tip;
void fx_follow(vec3 tip) {
    const vec3 way = v3_sub(tip, own_tip);
    if (v3_len(way) < 1) for (int i = 0; i < part_count; i++) if (parts[i].own) parts[i].pos = v3_add(parts[i].pos, way);
    own_tip = tip;
}

void fx_reset(void) { part_count = streak_count = flash_count = 0; memset(roots, 0, sizeof roots); }
void fx_open(float sky) { open_sky = smoothf(0, 0.4f, sky); }

void fx_flash(vec3 pos, float radius, const float rgb[3], float seconds) {
    int at = flash_count;
    if (flash_count == MAX_FLASHES) {                          /* the farthest gives way */
        at = 0;
        for (int i = 1; i < flash_count; i++) if (v3_dist(flashes[i].pos, eye_at) > v3_dist(flashes[at].pos, eye_at)) at = i;
        if (v3_dist(flashes[at].pos, eye_at) <= v3_dist(pos, eye_at)) return;
    } else flash_count++;
    const float dim = lerpf(0.4f, 1, day);
    flashes[at] = (flash){ pos, radius, { rgb[0] * dim, rgb[1] * dim, rgb[2] * dim }, seconds, 0 };
}
void fx_streak(vec3 a, vec3 b, u32 color, float width, float glow, float speed, float seconds) {
    if (streak_count < MAX_STREAKS) streaks[streak_count++] = (streak){ a, b, color, width, glow, speed, seconds, 0 };
}

void fx_burst(burst kind, vec3 pos, vec3 n, float much, u32 color) {
    #define EACH(count) for (int i_ = number((count) * much); i_ > 0; i_--)
    switch (kind) {
    case BURST_CHIPS:
        EACH(12) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(0.5f, 2)), n, R(1, 3)), R(0.4f, 0.9f), maxf(R(0.006f, 0.018f), seen(pos) * 0.42f), CHIP, color); p->gravity = 9.8f; p->spin = R(-9, 9); }
        EACH(4) { particle *p = add(pos, v3_mad(v3_mul(sphere(), 0.3f), n, 0.6f), R(0.6f, 1.2f), 0.12f, SMOKE, (color & 0xffffff) | 0x38000000); p->grow = 0.4f; p->drag = 2; }
        break;
    case BURST_SPARKS:
        EACH(14) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(1, 4)), n, R(1, 4)), R(0.15f, 0.5f), R(0.006f, 0.014f), SPARK, color); p->gravity = 7; p->glow = 14; p->stretch = 0.03f; }
        break;
    case BURST_DUST:
        EACH(8) { particle *p = add(pos, v3_mad(v3_mul(sphere(), R(0.3f, 1.2f)), n, 0.7f), R(0.9f, 2.4f), R(0.15f, 0.45f), SMOKE, color); p->grow = 0.6f; p->drag = 1.8f; }
        break;
    case BURST_SMOKE:
        EACH(10) { particle *p = add(pos, v3_add(v3_mul(sphere(), 0.7f), v3(0, 0.6f, 0)), R(1.5f, 3.5f), R(0.2f, 0.5f), SMOKE, color); p->grow = 0.7f; p->drag = 1.2f; }
        break;
    case BURST_FIRE:
        EACH(10) { particle *p = add(pos, v3_add(v3_mul(sphere(), 1.1f), v3(0, 1.2f, 0)), R(0.3f, 0.8f), R(0.12f, 0.3f), FLAME, 0xff3070ff); p->glow = 9; p->drag = 1.5f; }
        break;
    case BURST_EXPLOSION: {
        /* The last of a rocket's pale trail goes with the blast: who fired looks along it, and it stood as a pale spot
           in the middle of the dark cloud */
        for (int i = 0; i < part_count; i++) {
            particle *p = &parts[i];
            const float left = p->life - p->age, most = 0.12f + v3_dist(p->pos, pos) * 0.02f;
            if (p->trail && left > most) { p->life *= most / left; p->age *= most / left; }
        }
        EACH(26) { particle *p = add(pos, v3_mul(sphere(), R(2, 7)), R(0.25f, 0.7f), R(0.4f, 1.1f), FLAME, 0xff3080ff); p->glow = 22; p->drag = 4; p->grow = 1.5f; }
        EACH(20) { particle *p = add(pos, v3_add(v3_mul(sphere(), R(1, 4)), v3(0, 1.5f, 0)), R(2, 5), R(0.6f, 1.4f), SMOKE, 0xb0282828); p->grow = 0.9f; p->drag = 1.6f; }
        EACH(40) { particle *p = add(pos, v3_mul(v3_add(sphere(), v3(0, 0.6f, 0)), R(4, 13)), R(0.5f, 1.4f), R(0.012f, 0.03f), SPARK, 0xff50a0ff); p->gravity = 9.8f; p->glow = 18; p->stretch = 0.03f; }
        add(pos, v3(0, 0, 0), 0.35f, 0.5f, RING, 0x40d8dce0)->grow = 26;
        const float c[3] = { 150, 80, 30 };
        fx_flash(v3_add(v3_mad(pos, n, 0.5f), v3(0, 0.8f, 0)), 26, c, 0.35f);
        break; }
    case BURST_SPLASH: {                                       /* a jet and drops out of the hole, a ring that runs away on the surface */
        /* A bullet makes a thin jet. What a blast throws up is a wide low crown of spray, not a column as high as a house */
        const float tall = sqrtf(much), crown = smoothf(1.5f, 3, much), high = lerpf(tall, 1.1f, crown);
        EACH(9 / (1 + crown)) {
            const float turn = R(0, 6.28f), out = R(0.35f, 1) * (0.35f + 2.6f * crown);
            particle *p = add(pos, v3(cosf(turn) * out, R(1.2f, 4.2f) * high, sinf(turn) * out), R(0.25f, 0.6f), maxf(R(0.02f, 0.045f) * tall, seen(pos) * 0.6f), SMOKE, crown > 0.5f ? 0x90e8e6e0 : 0xc8f0ece4);
            p->grow = 0.12f + 0.5f * crown; p->gravity = 9.8f; p->stretch = 0.6f * (1 - 0.7f * crown);
        }
        EACH(16) { particle *p = add(pos, v3(R(-1.3f, 1.3f) * tall, R(1, 3.8f) * lerpf(tall, 1.3f, crown), R(-1.3f, 1.3f) * tall), R(0.35f, 0.85f), maxf(R(0.004f, 0.010f), seen(pos) * 0.45f), DROP, 0xe0f4f0e8); p->gravity = 9.8f; p->stretch = 0.35f; }
        EACH(3) { particle *p = add(v3_add(pos, v3(0, 0.1f, 0)), v3(R(-0.3f, 0.3f), R(0.3f, 0.8f), R(-0.3f, 0.3f)), R(0.5f, 1), 0.10f * tall, SMOKE, 0x58f0ece8); p->grow = 0.4f; p->drag = 2; }
        /* Lying flat: along a level way it is as wide to the side */
        for (int i = 0; i < 2; i++) {
            particle *p = add(v3_add(pos, v3(0, 0.03f, 0)), v3_mul(v3_norm(v3(eye_at.x - pos.x, 0, eye_at.z - pos.z)), 0.01f), i ? 1.3f : 0.6f, 0.04f * tall, RING, i ? 0x30e8e4dc : 0x58f0ece8);
            p->stretch = 1e-3f; p->drag = 0; p->grow = (i ? 0.55f : 0.9f) * minf(tall, 2);
        }
        break; }
    case BURST_ENERGY:
        EACH(18) { particle *p = add(pos, v3_mul(sphere(), R(1, 5)), R(0.12f, 0.35f), clampf(R(0.006f, 0.016f), seen(pos) * 0.8f, 0.008f + seen(pos) * 2), SPARK, color); p->glow = 24; p->drag = 3; p->stretch = 0.5f; }
        break;
    case BURST_LEAVES:
        EACH(16) { particle *p = add(v3_add(pos, v3(R(-1.5f, 1.5f), R(1, 4), R(-1.5f, 1.5f))), v3(R(-0.6f, 0.6f), -0.4f, R(-0.6f, 0.6f)), R(1.5f, 3), R(0.02f, 0.05f), CHIP, color); p->gravity = 0.5f; p->drag = 1; p->spin = R(-4, 4); }
        break;
    }
}

/* --- shots --- */
static void roots_frame(float dt) {
    for (int n = 0; n < MAX_ROOTS; n++) {
        root *k = &roots[n];
        if (k->left <= 0) continue;
        const float weak = smoothf(0, 0.06f, k->left);
        /* From the side it looks thin, and what comes over the net begins farther on; it follows the last clouds, that no gap opens */
        const int own = k->size < 1, count = own ? 24 : ROOT_PARTS;
        for (int i = 0; i < count; i++) {
            const float t = ((float)i + (own ? R(0, 1) : R(0.3f, 0.7f))) / (float)count, end = 5.4f + 16 * (0.15f - k->left);
            const float far = own ? 2.7f * t * sqrtf(t) : (powf(1 + 3 * end, t) - 1) / 3;       /* as close together as they are wide */
            const float wide = maxf((0.020f + 0.060f * far) * (own ? 1 : 1.7f), seen(k->at) * 1.2f / k->size);
            particle *p = add(v3_mad(v3_mad(k->at, k->dir, far * k->size), sphere(), wide * 0.3f * k->size), v3(0, 0, 0), 1, wide * R(0.85f, 1.25f) * k->size, FLAME, fade(i % 3 ? 0xff3c88ff : 0xff80d0ff, weak * (1 - 0.6f * t * t)));
            p->glow = glare(22); p->once = 1;
        }
        k->left -= dt;
    }
}
/* core: half width of the ball of light. tongue, wide: length and half width of the flame ahead. color: 0xAABBGGRR, its light too */
typedef struct flare { float core, tongue, wide; u8 petals, sparks, smoke; u32 color; float light, reach; } flare;
static const flare flares[GUN_COUNT] = {
    [GUN_PISTOL] = { 0.050f, 0.20f, 0.040f, 3, 4, 1, 0xff58b4ff, 26, 9 },
    [GUN_RIFLE] = { 0.065f, 0.36f, 0.055f, 5, 5, 2, 0xff58b4ff, 40, 12 },
    [GUN_SHOTGUN] = { 0.090f, 0.44f, 0.095f, 6, 12, 3, 0xff4ca4ff, 52, 13 },
    [GUN_COIL] = { 0.070f, 0.16f, 0.030f, 4, 6, 0, 0xffffc884, 26, 9 },
    [GUN_RAIL] = { 0.130f, 0.60f, 0.070f, 6, 14, 3, 0xffffc070, 70, 15 },
    [GUN_LASER] = { 0.040f, 0, 0, 0, 0, 0, 0xff4058ff, 9, 5 },
    [GUN_TESLA] = { 0.050f, 0, 0, 3, 2, 0, 0xffffb090, 12, 7 },
    [GUN_PLASMA] = { 0.085f, 0.12f, 0.050f, 0, 5, 0, 0xffffb050, 26, 9 },
    [GUN_FLAME] = { 0, 0.22f, 0.050f, 0, 0, 0, 0xff3c80ff, 12, 8 },
    [GUN_ROCKET] = { 0.120f, 0.55f, 0.110f, 4, 14, 9, 0xff4ca0ff, 60, 14 },
    [GUN_DRONE] = { 0.130f, 0.24f, 0.060f, 4, 3, 0, 0xff3850ff, 26, 11 },
};

static void light_flash(vec3 pos, u32 color, float bright, float reach, float seconds) {
    float rgb[3];
    for (int i = 0; i < 3; i++) { const float c = (float)(color >> i * 8 & 255) / 255; rgb[i] = c * c * bright; }
    fx_flash(pos, reach, rgb, seconds);
}

void fx_muzzle(fx_gun gun, vec3 at, vec3 dir, float size) {
    const flare *const f = &flares[gun];
    const float few = worth(at), least = seen(at) * 1.6f;
    const int first = part_count;
    if (f->core > 0) {
        /* A wide weak glow around a small hot middle: one strong ball would show its rim */
        particle *p = add(v3_mad(at, dir, f->core * 0.8f * size), v3(0, 0, 0), 0.085f, maxf(f->core * 2.6f * size, least * 1.5f), SPARK, f->color);
        p->glow = 11 * lerpf(0.12f, 1, day);
        p = add(p->pos, v3(0, 0, 0), 0.07f, maxf(f->core * 0.9f * size, least), SPARK, hot(f->color));
        p->glow = glare(70);
    }
    for (int i = 0; i < 2 && f->tongue > 0; i++) {
        const float half = f->tongue * size * (i ? 0.32f : 0.5f), wide = maxf(f->wide * size * (i ? 0.6f : 1), least * 0.6f);
        particle *p = add(v3_mad(at, dir, half * 1.05f), v3_mul(dir, 0.3f), 0.08f, wide, FLAME, i ? 0xffb0e4ff : f->color);
        p->stretch = maxf(half / wide - 1, 0.01f) / 0.3f; p->glow = glare(i ? 80 : 55); p->drag = 0;
    }
    for (int i = 0; i < f->petals; i++) {                      /* the star that gas makes at the crown */
        const vec3 way = v3_norm(v3_mad(beside(sphere(), dir), dir, R(0.15f, 0.7f)));
        const float half = maxf(f->tongue, f->core * 3) * size * R(0.16f, 0.32f), wide = maxf(f->core * 0.32f * size, least * 0.4f);
        particle *p = add(v3_mad(at, way, half * 0.8f), v3_mul(way, 0.3f), R(0.045f, 0.075f), wide, SPARK, f->color);
        p->stretch = maxf(half / wide - 1, 0.01f) / 0.3f; p->glow = glare(45); p->drag = 0;
    }
    if (size < 1) for (int i = first; i < part_count; i++) parts[i].own = 1;
    for (int i = number((float)f->sparks * few); i > 0; i--) {
        particle *p = add(at, v3_mul(cone(dir, 0.35f), R(4, 13) * size), R(0.06f, 0.2f), 0.006f * size, SPARK, f->color);
        p->glow = glare(24); p->gravity = 5; p->stretch = 0.12f / size; p->drag = 3;
    }
    for (int i = number((float)f->smoke * few); i > 0; i--) {
        particle *p = add(v3_mad(at, dir, 0.08f * size), v3_add(v3_mul(cone(dir, 0.3f), R(0.4f, 1.8f) * size), v3(0, 0.15f, 0)), R(0.4f, 1), 0.05f * size, SMOKE, 0x38b4b4b4);
        p->grow = 0.35f * size; p->drag = 3;
    }
    if (gun == GUN_FLAME) {                                    /* its root burns on until the next burst of fuel, see roots_frame */
        int to = 0;
        for (int i = 0; i < MAX_ROOTS; i++) {
            if (roots[i].left > 0 && v3_dist(roots[i].at, at) < 1) { to = i; break; }
            if (roots[i].left < roots[to].left) to = i;
        }
        roots[to] = (root){ at, dir, size, 0.15f };
    }
    /* A little ahead: right at the barrel it would only bleach the hands */
    if (v3_dist(at, eye_at) < 90) light_flash(v3_add(v3_mad(at, dir, 0.7f), v3(0, 0.12f, 0)), f->color, f->light, f->reach, 0.085f);
}

static void arc(vec3 a, vec3 b, float width) {                 /* jagged, less so close to the eye */
    enum { KINKS = 9 };
    const float wild = minf(v3_dist(a, b) * 0.04f, 0.28f);
    vec3 from = a;
    for (int i = 1; i <= KINKS; i++) {
        const vec3 on = v3_lerp(a, b, (float)(i * i) / (KINKS * KINKS)), to = v3_mad(on, sphere(), i < KINKS ? wild * minf(v3_dist(on, eye_at) * 0.16f, 1) : 0);
        fx_streak(from, to, 0xffffb090, width, 34, 0, 0.09f);
        if (i == 4 || i == 6) fx_streak(to, v3_mad(v3_mad(to, sphere(), wild * 1.6f), v3_sub(to, from), 0.8f), 0xffff9c80, width * 0.6f, 22, 0, 0.07f);
        from = to;
    }
}

void fx_shot(fx_gun gun, vec3 from, vec3 to) {
    switch (gun) {
    case GUN_PISTOL: fx_streak(from, to, 0xb870c8ff, 0.016f, 30, 330, 0); break;
    case GUN_RIFLE: fx_streak(from, to, 0xc878ccff, 0.020f, 36, 480, 0); break;
    case GUN_SHOTGUN: fx_streak(from, to, 0x9068c0ff, 0.012f, 24, 300, 0); break;
    case GUN_COIL: fx_streak(from, to, 0xd0ffc884, 0.022f, 34, 900, 0); fx_streak(from, to, 0x50ffb878, 0.016f, 8, 0, 0.16f); break;
    case GUN_RAIL:
        fx_streak(from, to, 0xffffe0c0, 0.030f, 60, 0, 0.14f);
        fx_streak(from, to, 0xa0ffb060, 0.080f, 14, 0, 0.45f);
        break;
    case GUN_LASER: case GUN_DRONE:
        fx_streak(from, to, 0xff3040ff, 0.034f, 26, 0, 0.13f);
        fx_streak(from, to, 0xffb0c0ff, 0.012f, 50, 0, 0.10f);
        break;
    case GUN_TESLA: arc(from, to, 0.020f); break;
    default: break;
    }
}

void fx_bolt(fx_gun gun, vec3 from, vec3 to) {
    const u32 color = flares[gun].color;
    const vec3 dir = v3_norm(v3_sub(to, from));
    /* The ball, its short tail, and what stays in the air so that the eye finds the way back */
    particle *p = add(to, v3(0, 0, 0), 1, maxf(minf(0.16f, v3_dist(to, eye_at) * 0.04f), seen(to) * 2.2f), SPARK, color);
    p->glow = glare(30); p->once = 1;
    p = add(to, v3(0, 0, 0), 1, maxf(minf(0.06f, v3_dist(to, eye_at) * 0.015f), seen(to)), SPARK, 0xffe8e8ff);
    p->glow = glare(60); p->once = 1;
    fx_streak(v3_mad(to, dir, -1.3f), to, color, 0.05f, 30, 0, 0);
    fx_streak(from, v3_mad(to, v3_sub(to, from), 0.35f), fade(color, 0.6f), 0.030f, 14, 0, 0.22f);       /* a little further, so that the next one joins it */
}

/* The model of an arrow is thinner than a ray of the picture some metres off, and from behind there is only its feathers:
   a strip as long as its shaft and a pale dot take over there. */
void fx_missile(vec3 from, vec3 to, vec3 dir, float half, float flown) {
    const float far = v3_dist(to, eye_at), wide = seen(to) * 0.6f, end_on = fabsf(v3_dot(dir, v3_mul(v3_sub(to, eye_at), 1 / maxf(far, 0.1f))));
    /* As if the sun or the moon caught it: lit like a flat sprite it is as dark as the grass behind it */
    const float pale = lerpf(0.12f, 16, day);
    if (far > 160) return;
    particle *p;
    const float side = day * (1 - smoothf(0.80f, 0.97f, end_on));
    if (wide > 0.005f) {
        /* From the side by day the haze behind it is as pale as it is: a dark rim, just behind it, keeps it apart */
        if (side > 0.05f) {
            p = add(v3_mad(to, v3_sub(to, eye_at), 0.02f / maxf(far, 0.1f)), dir, 1, wide * 2.3f, CHIP, fade(0xff181c20, side * smoothf(0.005f, 0.012f, wide)));
            p->once = 1; p->stretch = maxf(half * 1.15f / (wide * 2.3f) - 1, 0.01f);
        }
        p = add(to, dir, 1, wide, CHIP, fade(0xffb8d0dc, smoothf(0.005f, 0.012f, wide)));
        p->once = 1; p->glow = pale; p->stretch = maxf(half / wide - 1, 0.01f);
    }
    if (far > 3) {
        p = add(v3_mad(to, dir, -half * 0.7f), v3(0, 0, 0), 1, seen(to) * 2.2f, SPARK, fade(0xfff8f8f4, smoothf(0.93f, 0.995f, end_on) * smoothf(3, 7, far)));
        p->once = 1; p->glow = 0.12f * (1 - day);              /* at night it would sink into the dark: as if it caught the moon */
    }
    /* There the trail is wider and denser too */
    if (flown > 2) fx_streak(v3_mad(from, dir, -half), v3_mad(to, dir, -half), fade(0xffffffff, lerpf(0.52f, 0.95f, side)), maxf(0.010f, seen(from) * lerpf(0.4f, 0.8f, side)), pale, 0, 0.35f);
}

void fx_rocket(vec3 from, vec3 to, vec3 dir, float dt) {
    const vec3 tail = v3_mad(to, dir, -0.35f);
    const float len = v3_dist(from, to);
    particle *p = add(tail, v3(0, 0, 0), 1, maxf(0.20f, seen(tail) * 2.4f), SPARK, 0xff58a8ff);
    p->glow = glare(26); p->once = 1;
    p = add(v3_mad(tail, dir, -0.22f), dir, 1, maxf(0.06f, seen(tail)), FLAME, 0xffa0dcff);
    p->glow = glare(60); p->once = 1; p->stretch = 4;
    /* Smoke all along the way, not where it happens to be when a frame is drawn */
    for (int i = number(minf(len * 2, 8)); i > 0; i--) {
        const vec3 at = v3_mad(v3_lerp(from, to, R(0, 1)), dir, -0.7f);
        const float clear = smoothf(3, 14, v3_dist(at, eye_at));                 /* who fired it looks along the whole trail and wants to see the hit */
        p = add(at, v3_mad(v3_mul(sphere(), 0.3f), dir, -R(0.5f, 2)), R(0.4f, 0.7f) + clear * R(0.3f, 1.2f), R(0.05f, 0.10f), SMOKE, fade(0x90989ca0, 0.25f + 0.75f * clear));
        p->grow = 0.10f + 0.22f * clear; p->drag = 2.5f; p->gravity = -0.1f; p->trail = 1;
    }
    for (int i = number(40 * dt); i > 0; i--) {
        p = add(tail, v3_mad(v3_mul(sphere(), 1.4f), dir, -R(2, 7)), R(0.12f, 0.35f), 0.008f, SPARK, 0xff58a8ff);
        p->glow = glare(30); p->stretch = 0.15f; p->gravity = 4;
    }
    light_flash(tail, 0xff58a8ff, 18, 9, 0.05f);
}

void fx_jet(vec3 pos, vec3 vel, float far, float dt) {
    const float size = 0.018f + 0.07f * minf(far, 9), much = maxf(set.particles, 0.7f) * worth(pos);       /* with too few it falls apart into balls */
    const float gap = minf(0.085f, maxf(far - size, 0) / maxf(v3_len(vel), 1));                             /* back to the one before it: one stream, no row of clouds */
    for (int i = (int)((190 + 160 * smoothf(3, 0.5f, far)) * dt * much + R(0, 1)); i > 0; i--) {
        particle *p = add(v3_mad(v3_mad(pos, sphere(), size * 0.5f), vel, -gap * R(0, 1)), v3_mad(v3(R(-0.4f, 0.4f), R(0, 0.9f), R(-0.4f, 0.4f)), vel, R(0.55f, 0.8f)), R(0.14f, 0.34f), size * R(0.7f, 1.2f), FLAME,
            i % 3 ? 0xff3078ff : 0xff70c8ff);
        p->glow = glare(26); p->grow = size * 1.8f; p->drag = 2; p->gravity = -1;
    }
    if (far > 5) for (int i = number(5 * dt); i > 0; i--) {
        particle *p = add(pos, v3_mad(v3(0, 1.2f, 0), vel, 0.2f), R(0.8f, 1.6f), size, SMOKE, 0x50242424);
        p->grow = 0.5f; p->drag = 1.5f; p->gravity = -0.3f;
    }
    if (R(0, 1) < 7 * dt) light_flash(pos, 0xff3c80ff, 20, 7, 0.14f);
}

/* --- hits --- */
static void puffs(vec3 pos, vec3 n, float count, float size, float up, u32 color) {
    /* They rise off the surface at once: where smoke meets something solid it is not drawn. Thin before one's own face */
    color = fade(color, lerpf(0.5f, 1, smoothf(1.2f, 4, v3_dist(pos, eye_at))));
    for (int i = number(count); i > 0; i--) {
        particle *p = add(v3_mad(pos, n, R(0.12f, 0.42f)), v3_mad(v3_mul(sphere(), 0.35f), n, up * R(0.3f, 1)), R(0.5f, 1.2f), size * R(0.7f, 1.3f), SMOKE, color);
        p->grow = size * 3.5f; p->drag = 3; p->gravity = 0.15f;
    }
}
/* Bits that fly off. long_: how many times longer than wide those are that point along their way, 0 = they tumble */
static void bits(vec3 pos, vec3 n, float count, float least, float most, float speed, float long_, u32 color) {
    for (int i = number(count); i > 0; i--) {
        const vec3 vel = v3_mul(v3_mad(v3_mul(sphere(), 0.75f), n, 1), speed * R(0.4f, 1.1f));
        particle *p = add(v3_mad(pos, n, 0.05f), vel, R(0.35f, 0.8f), maxf(R(least, most), seen(pos) * 0.42f), CHIP, shade(color, R(0.75f, 1.15f)));
        p->gravity = 9.8f; p->spin = R(-14, 14); p->drag = 0.8f;
        if (long_ > 0) p->stretch = long_ * R(0.6f, 1.2f) / maxf(speed, 0.5f);
    }
}
static void sparks(vec3 pos, vec3 n, float count, float speed) {
    for (int i = number(count); i > 0; i--) {
        particle *p = add(v3_mad(pos, n, 0.02f), v3_mul(v3_mad(sphere(), n, 0.9f), speed * R(0.3f, 1.2f)), R(0.18f, 0.5f), maxf(R(0.006f, 0.011f), seen(pos) * 0.85f), SPARK, 0xff68b8ff);
        p->gravity = 8; p->glow = glare(60); p->stretch = 1.6f / maxf(speed, 1); p->drag = 1.5f;
    }
}

void fx_impact(fx_stuff stuff, vec3 pos, vec3 n, float much, u32 color) {
    const float k = much * worth(pos);
    if (v3_dist(pos, eye_at) > 140) return;
    switch (stuff) {
    case STUFF_DIRT:
        if (!color) color = 0xff5c7c94;
        puffs(pos, n, 6 * k, 0.10f, 2.6f, fade(color, 0.62f));
        bits(pos, n, 9 * k, 0.003f, 0.010f, 3.2f, 0, shade(color, 0.6f));
        break;
    case STUFF_WOOD:
        if (!color) color = 0xff6c9cc0;
        bits(pos, n, 9 * k, 0.003f, 0.0055f, 2.8f, 5, color);    /* splinters */
        bits(pos, n, 8 * k, 0.006f, 0.014f, 2.2f, 0.7f, shade(color, 0.85f));
        puffs(pos, n, 3.5f * k, 0.05f, 0.5f, fade(color, 0.5f));
        break;
    case STUFF_STONE:
        if (!color) {                                          /* a wall of concrete is as light as its dust: dark chips and a dark, dense cloud show on it */
            bits(pos, n, 14 * k, 0.006f, 0.016f, 2.8f, 0.4f, 0xff40464a);
            bits(pos, n, 8 * k, 0.005f, 0.013f, 3.2f, 0.4f, 0xffc4ccd0);
            puffs(pos, n, 9 * k, 0.11f, 1.8f, 0xd05e5e5c);
        } else {
            bits(pos, n, 11 * k, 0.004f, 0.013f, 3.2f, 0.5f, shade(color, 0.85f));
            puffs(pos, n, 5 * k, 0.08f, 1.8f, fade(color, 0.6f));
        }
        sparks(pos, n, 2 * k, 4);
        break;
    case STUFF_METAL: {
        sparks(pos, n, 13 * k, 5.5f);
        particle *p = add(v3_mad(pos, n, 0.03f), v3(0, 0, 0), 0.06f, maxf(0.05f, seen(pos) * 1.2f), SPARK, 0xff80d0ff);
        p->glow = glare(50);
        if (color) bits(pos, n, 5 * k, 0.003f, 0.007f, 2.4f, 0.7f, color);
        puffs(pos, n, 1 * k, 0.05f, 0.7f, 0x40888888);
        break; }
    case STUFF_PLANT:
        if (!color) color = 0xff3c7c58;
        bits(pos, n, 12 * k, 0.004f, 0.010f, 1.8f, 2.5f, color);
        break;
    }
}

void fx_blood(vec3 pos, vec3 out, float much) {
    const float k = much * worth(pos);
    if (v3_dist(pos, eye_at) > 100) return;
    for (int i = number(10 * k); i > 0; i--) {                 /* drops: small, dark and soon gone, longer the faster they fall */
        const vec3 vel = v3_add(v3_mul(v3_mad(v3_mul(sphere(), 0.55f), out, 0.9f), R(0.5f, 2.2f)), v3(0, R(0, 0.9f), 0));
        particle *p = add(v3_mad(pos, sphere(), 0.02f), vel, R(0.22f, 0.45f), maxf(R(0.003f, 0.006f), seen(pos) * 0.4f), DROP, shade(0xff080836, R(0.7f, 1.1f)));
        p->gravity = 9.8f; p->stretch = 0.5f; p->drag = 0.3f;
    }
    for (int i = number(2 * k); i > 0; i--) {                  /* a dark breath of it, no wider than a hand */
        particle *p = add(v3_mad(pos, out, R(0.03f, 0.08f)), v3_mad(v3_mul(sphere(), 0.12f), out, R(0.2f, 0.5f)), R(0.16f, 0.3f), R(0.015f, 0.028f), DROP, 0x80080824);
        p->grow = 0.07f; p->drag = 4; p->gravity = 1.6f;
    }
}

/* --- fire --- */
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
    for (int i = (int)(300 * dt + R(0, 1)); i > 0; i--) {
        const int core = i % 3 == 0;
        const vec3 from = v3_mad(v3_add(pos, v3_mul(sphere(), (core ? 0.03f : 0.06f) * size)), vel, -dt * R(0, 1));
        particle *p = add(from, v3_mad(v3(R(-0.05f, 0.05f), R(0.5f, core ? 0.8f : 1.15f) * size, R(-0.05f, 0.05f)), vel, 0.82f),
            R(0.10f, core ? 0.24f : 0.38f), (core ? R(0.03f, 0.05f) : R(0.035f, 0.07f)) * size, FLAME, core ? 0xff80dcff : 0xff3080ff);
        p->glow = core ? 16 : 8; p->grow = -0.12f * size; p->drag = 0.6f; p->stretch = 0.05f;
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

/* From a to b as a row of long soft sprites, each as long and as wide as its distance to the eye wants it */
static u32 streak_draw(const streak *k, vec3 a, vec3 b, float alpha, u32 n) {
    const vec3 way = v3_sub(b, a), dir = v3_norm(way);
    const float len = v3_len(way);
    float t = 0;
    for (int i = 0; i < STREAK_PARTS && t < len - 1e-3f && n < ENG_MAX_SPRITES; i++) {
        const float near = v3_dist(v3_mad(a, dir, t), eye_at);
        float step = maxf(maxf(near * 0.45f, 0.15f), (len - t) / (float)(STREAK_PARTS - i) * (i > STREAK_PARTS / 2 ? 1 : 0.1f));
        if (step > (len - t) * 0.7f) step = len - t;
        /* They reach into each other, but neither back past the barrel nor on past the end */
        const int first = i == 0, last = t + step > len - 1e-3f;
        const vec3 mid = v3_mad(a, dir, t + step * (0.5f + (float)(first - last) * 0.05f));
        const float dist = v3_dist(mid, eye_at), wide = maxf(minf(k->width, dist * 0.02f), dist * 0.003f), half = maxf(step * (first || last ? 0.8f : 1.3f), wide * 1.01f);
        const float along = k->speed > 0 ? lerpf(0.35f, 1, (t + step * 0.5f) / len) : 1;      /* a tracer is brightest at its head */
        sprites[n++] = (eng_sprite){ { mid.x, mid.y, mid.z }, wide, { dir.x, dir.y, dir.z }, 0, fade(k->color, alpha * along), k->glow < 1 ? k->glow : glare(k->glow) * 0.85f, SPARK, half / wide - 1 };
        t += step;
    }
    return n;
}
/* A tracer's tail follows its head by this much, or the shot would be over before anybody has seen it */
#define TAIL 0.05f
static u32 streaks_frame(u32 n, float dt) {
    for (int i = 0; i < streak_count;) {
        streak *k = &streaks[i];
        k->age = aged(k->age, dt);
        const float len = v3_dist(k->a, k->b), head = k->speed > 0 ? minf(k->speed * k->age, len) : len, tail = k->speed > 0 ? k->speed * maxf(k->age - TAIL, 0) : 0;
        if (k->speed > 0 ? tail >= len : k->life > 0 && k->age >= k->life) { *k = streaks[--streak_count]; continue; }
        const vec3 dir = v3_norm(v3_sub(k->b, k->a));
        n = streak_draw(k, v3_mad(k->a, dir, tail), v3_mad(k->a, dir, head), k->speed > 0 || k->life <= 0 ? 1 : 1 - k->age / k->life, n);
        if (k->speed <= 0 && k->life <= 0) *k = streaks[--streak_count]; else i++;
    }
    return n;
}

void fx_frame(vec3 eye, vec3 wind, float dt) {
    static sort_key order[MAX_PARTICLES];
    eye_at = eye;
    day = clampf(eng_env_get()->sun_color[0] / 12, 0, 1) * open_sky;
    for (int i = 0; i < part_count;) {
        particle *p = &parts[i];
        if (p->once) { if (p->once++ == 1) i++; else *p = parts[--part_count]; continue; }      /* made anew every frame */
        p->age = aged(p->age, dt);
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
    roots_frame(dt);
    for (int i = 0; i < part_count; i++) { const vec3 d = v3_sub(parts[i].pos, eye); order[i] = (sort_key){ v3_dot(d, d), (u32)i }; }
    qsort(order, (size_t)part_count, sizeof *order, by_distance);
    for (int i = 0; i < part_count; i++) {
        const particle *p = &parts[order[i].i];
        const float t = p->age / p->life;
        const float a = p->kind == SMOKE ? smoothf(0, 0.15f, t) * (1 - t) : p->kind == CHIP ? 1 - smoothf(0.8f, 1, t) : p->kind == DROP ? 1 - smoothf(0.5f, 1, t) : 1 - t * t;
        sprites[i] = (eng_sprite){ { p->pos.x, p->pos.y, p->pos.z }, p->size, { p->vel.x, p->vel.y, p->vel.z }, p->rot,
            (p->color & 0xffffff) | (u32)((float)(p->color >> 24) * a) << 24, p->glow * (1 - t), p->kind, p->stretch };
    }
    eng_sprites_set(sprites, streaks_frame((u32)part_count, dt));
    for (int i = 0; i < flash_count;) { flashes[i].age = aged(flashes[i].age, dt); if (flashes[i].age >= flashes[i].life) flashes[i] = flashes[--flash_count]; else i++; }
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
