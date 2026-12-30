#include "phys/phys.h"
#include "sim/content.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { if (++failures < 40) { printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec * 1e-3; }

/* Collision boxes straight from common/data/models.def, without the content loader. */
typedef struct model { char id[40]; int first, count; } model;
static model models[MAX_MODELS]; static box boxes[MAX_MODEL_BOXES]; static int model_count, box_count;
static void load_models(void) {
    FILE *f = fopen("common/data/models.def", "r"); if (!f) die("run from the project root");
    char line[256];
    while (fgets(line, sizeof line, f)) {
        box b;
        if (sscanf(line, "model %39s", models[model_count].id) == 1) models[model_count++].first = box_count;
        else if (sscanf(line, " box %f %f %f %f %f %f", &b.center.x, &b.center.y, &b.center.z, &b.half.x, &b.half.y, &b.half.z) == 6) { boxes[box_count++] = b; models[model_count - 1].count++; }
    }
    fclose(f);
}
static u32 add(phys *p, const char *id, body_kind kind, vec3 pos, float yaw, float scale) {
    for (int i = 0; i < model_count; i++) if (!strcmp(models[i].id, id)) return phys_add(p, kind, (u32)i, pos, yaw, scale, boxes + models[i].first, models[i].count);
    die("no model %s", id);
}
#define RADIUS 0.35f
#define HEIGHT 1.8f
#define STEP 0.35f
#define TICK (1 / 60.f)

/* The slow, obvious reference: how deep the capsule is inside any box. */
static float depth_of(const phys_body *b, vec3 feet, float radius, float height) {
    float worst = 0;
    for (int i = 0; i < b->box_count; i++) {
        const vec3 q = yaw_rotate(v3_sub(feet, b->pos), -b->yaw), m = v3_mul(b->boxes[i].center, b->scale), h = v3_mul(b->boxes[i].half, b->scale);
        const float ex = maxf(fabsf(q.x - m.x) - h.x, 0), ez = maxf(fabsf(q.z - m.z) - h.z, 0);
        const float lo = q.y + radius, hi = q.y + height - radius, ey = maxf(maxf(lo - (m.y + h.y), m.y - h.y - hi), 0);
        worst = maxf(worst, radius - sqrtf(ex * ex + ey * ey + ez * ez));
    }
    return worst;
}
static float reference_ray(const phys_body *b, vec3 o, vec3 d, float max_t) {
    const vec3 lo = yaw_rotate(v3_sub(o, b->pos), -b->yaw), ld = yaw_rotate(d, -b->yaw); float best = max_t;
    for (int i = 0; i < b->box_count; i++) {
        float t0 = 0, t1 = best;
        for (int k = 0; k < 3; k++) {
            const float m = (&b->boxes[i].center.x)[k] * b->scale, h = (&b->boxes[i].half.x)[k] * b->scale, p = (&lo.x)[k], v = (&ld.x)[k];
            if (fabsf(v) < 1e-9f) { if (fabsf(p - m) > h) t1 = -1; continue; }
            const float a = (m - h - p) / v, c = (m + h - p) / v; t0 = maxf(t0, minf(a, c)); t1 = minf(t1, maxf(a, c));
        }
        if (t0 <= t1) best = minf(best, t0);
    }
    return best;
}

static terrain *slope_terrain(float gx, float gz) {
    terrain *t = calloc(1, sizeof *t);
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) t->height[z * TERRAIN_N + x] = ((float)x - 1024) * 2 * gx + ((float)z - 1024) * 2 * gz;
    return t;
}
static void walk_for(const phys *p, capsule_state *c, float vx, float vz, int ticks) {
    for (int i = 0; i < ticks; i++) { c->vel.x = vx; c->vel.z = vz; c->vel.y -= 20 * TICK; phys_capsule_move(p, c, RADIUS, HEIGHT, STEP, TICK, BODY_SOLID, PHYS_NONE); }
}

static void test_flat(void) {
    terrain *t = slope_terrain(0, 0); phys *p = phys_create(t);
    /* Falls and stands without jitter, on ground and on a box's edge. */
    capsule_state c = { .pos = v3(0, 3, 0) }; walk_for(p, &c, 0, 0, 120);
    CHECK(c.grounded && c.pos.y == 0, "y %f", c.pos.y);
    const u32 crate = add(p, "loot_crate", BODY_LOOT, v3(10, 0, 0), 0.4f, 1);
    c = (capsule_state){ .pos = v3(10.6f, 1.5f, 0) }; walk_for(p, &c, 0, 0, 100);
    const vec3 rest = c.pos; walk_for(p, &c, 0, 0, 200);
    CHECK(c.grounded && fabsf(c.pos.y - 0.7f) < 1e-4f && c.ground_body == crate && v3_dist(rest, c.pos) == 0, "rest %f %f", c.pos.x, c.pos.y);
    /* Every speed and angle against a thin wall and a door leaf. */
    const u32 wall = add(p, "wall_wood", BODY_PIECE, v3(0, 0, -20), 0, 1), door = add(p, "door_wood", BODY_PIECE, v3(100, 0, 0), 1.1f, 1);
    for (int i = 0; i < 400; i++) {
        const float a = ((float)i / 400 - 0.5f) * 2.2f, speed = 1 + 59 * (float)(i % 20) / 19;
        c = (capsule_state){ .pos = v3(-tanf(a) * -0.8f, 0, -19.2f), .grounded = 1 };
        c.pos.x = clampf(c.pos.x, -1, 1);
        for (int k = 0; k < 2; k++) { c.vel = v3(0, -1, -speed); phys_capsule_move(p, &c, RADIUS, HEIGHT, STEP, TICK, BODY_SOLID, PHYS_NONE); CHECK(c.pos.z > -20 + 0.1f + RADIUS - 1e-3f, "tunnelled at %f m/s: z %f", speed, c.pos.z); }
        const vec3 dir = yaw_rotate(v3(0, 0, -1), 1.1f);
        c = (capsule_state){ .pos = v3_mad(v3_add(v3(100, 0, 0), yaw_rotate(v3(0.6f, 0, 0), 1.1f)), dir, -0.9f), .grounded = 1, .vel = v3_mul(dir, speed) };
        phys_capsule_move(p, &c, RADIUS, HEIGHT, STEP, TICK, BODY_SOLID, PHYS_NONE);
        CHECK(depth_of(phys_get(p, door), c.pos, RADIUS, HEIGHT) < 2e-3f, "in the door");
        CHECK(yaw_rotate(v3_sub(c.pos, v3(100, 0, 0)), -1.1f).z > 0, "through the door at %f m/s", speed);
    }
    /* An open door is no obstacle, but can still be aimed at. */
    phys_set_solid(p, door, 0);
    c = (capsule_state){ .pos = v3_add(v3(100, 0, 0), yaw_rotate(v3(0.6f, 0, 1), 1.1f)), .grounded = 1 };
    const vec3 through = v3_mul(yaw_rotate(v3(0, 0, -1), 1.1f), 5); walk_for(p, &c, through.x, through.z, 30);
    CHECK(yaw_rotate(v3_sub(c.pos, v3(100, 0, 0)), -1.1f).z < -0.5f, "open door blocks");
    ray_hit hit;
    CHECK(phys_raycast(p, v3_add(v3(100, 1, 0), yaw_rotate(v3(0.6f, 0, 2), 1.1f)), yaw_rotate(v3(0, 0, -1), 1.1f), 5, BODY_BIT(BODY_PIECE), PHYS_NONE, &hit) && hit.body == door && fabsf(hit.t - 1.95f) < 1e-3f, "door ray");
    /* Slides along a wall: the sideways speed stays. */
    c = (capsule_state){ .pos = v3(-1, 0, -19.4f), .grounded = 1 }; walk_for(p, &c, 2, -3, 45);
    CHECK(c.touching_wall && fabsf(c.pos.x - 0.5f) < 0.01f, "slide x %f", c.pos.x);
    CHECK(phys_raycast(p, v3(0, 1, 0), v3(0, 0, -1), 100, BODY_SOLID, PHYS_NONE, &hit) && hit.body == wall && fabsf(hit.pos.z + 19.9f) < 1e-3f && hit.normal.z == 1, "wall ray %f body %u z %f n %f", hit.t, hit.body, hit.pos.z, hit.normal.z);

    /* The doorway, straight and turned, dead centre and a little off. */
    for (int i = 0; i < 40; i++) {
        const float yaw = (float)i * 0.37f; const vec3 at = v3(200 + (float)i * 10, 0, 0);
        add(p, "doorway_wood", BODY_PIECE, at, yaw, 1);
        c = (capsule_state){ .pos = v3_add(at, yaw_rotate(v3((float)(i % 5 - 2) * 0.2f, 0, 1.5f), yaw)), .grounded = 1 };
        const vec3 v = yaw_rotate(v3(0, 0, -4), yaw); walk_for(p, &c, v.x, v.z, 60);
        CHECK(yaw_rotate(v3_sub(c.pos, at), -yaw).z < -1, "stuck in doorway %d", i);
    }
    /* Stairs, all four, at any yaw and walking or running speed, up and back down. */
    static const char *const stairs[] = { "stairs_wood", "stairs_scrap", "stairs_concrete", "stairs_composite", "roof_wood" };
    for (int i = 0; i < 60; i++) {
        const float yaw = (float)i * 0.61f, speed = 1.5f + (float)(i % 7); const vec3 at = v3(200 + (float)i * 10, 0, 100);
        add(p, stairs[i % 5], BODY_PIECE, at, yaw, 1);
        add(p, "floor_wood", BODY_PIECE, v3_add(at, yaw_rotate(v3(0, 3, -3), yaw)), yaw, 1);
        c = (capsule_state){ .pos = v3_add(at, yaw_rotate(v3(0.3f, 0, 2.6f), yaw)), .grounded = 1 };
        vec3 v = yaw_rotate(v3(0, 0, -speed), yaw); int air = 0;
        for (int k = 0; k < (int)(5.2f / speed * 60); k++) { walk_for(p, &c, v.x, v.z, 1); air += !c.grounded; }
        CHECK(fabsf(c.pos.y - 3) < 1e-3f && !air, "stairs %d: y %f, %d ticks in the air", i, c.pos.y, air);
        for (int k = 0; k < (int)(5.2f / speed * 60); k++) { walk_for(p, &c, -v.x, -v.z, 1); air += !c.grounded; }
        CHECK(fabsf(c.pos.y) < 1e-3f && !air, "down stairs %d: y %f, %d ticks in the air", i, c.pos.y, air);
    }
    /* Higher than a step is a wall. A low roof keeps one off the step below it. */
    add(p, "ruin_floor", BODY_PROP, v3(-100, 0.3f, 0), 0, 1); c = (capsule_state){ .pos = v3(-95, 0, 0), .grounded = 1 }; walk_for(p, &c, -4, 0, 120);
    CHECK(c.pos.x > -96.7f && c.pos.y == 0, "climbed 0.6 m");
    static const box low[2] = { { { 0, 0.15f, 0 }, { 2, 0.15f, 2 } }, { { 0, 2.5f, 0 }, { 2, 0.5f, 2 } } };
    phys_add(p, BODY_PROP, 0, v3(-200, 0, 0), 0, 1, low, 2); c = (capsule_state){ .pos = v3(-196, 0, 0), .grounded = 1 }; walk_for(p, &c, -4, 0, 120);
    CHECK(c.pos.x > -197.7f && c.pos.y == 0, "squeezed under a roof: %f %f", c.pos.x, c.pos.y);
    /* Jumping against a ceiling. */
    c = (capsule_state){ .pos = v3(-200, 0.3f, 0), .vel = v3(0, 40, 0) };
    phys_add(p, BODY_PROP, 0, v3(-300, 1, 0), 0, 1, low, 2); c.pos = v3(-300, 1.3f, 0); phys_capsule_move(p, &c, RADIUS, 1.5f, STEP, TICK, BODY_SOLID, PHYS_NONE);
    CHECK(fabsf(c.pos.y - 1.5f) < 1e-3f && c.vel.y <= 0, "ceiling %f", c.pos.y);
    /* A wall built on top of somebody lets him out. */
    c = (capsule_state){ .pos = v3(0.4f, 0, -20.05f), .grounded = 1 }; walk_for(p, &c, 0, 0, 5);
    CHECK(depth_of(phys_get(p, wall), c.pos, RADIUS, HEIGHT) < 2e-3f && c.pos.y < 0.01f, "still in the wall");
    phys_destroy(p); free(t);
}

static void test_slopes(void) {
    static const float degrees[] = { 20, 40, 48, 52, 60, 75 };
    for (size_t i = 0; i < COUNT(degrees); i++) for (int turn = 0; turn < 4; turn++) {
        const float g = tanf(degrees[i] * PI_F / 180), a = 0.3f + (float)turn * 1.7f;
        terrain *t = slope_terrain(g * cosf(a), g * sinf(a)); phys *p = phys_create(t);
        capsule_state c = { .pos = v3(3, terrain_height(t, 3, 4), 4), .grounded = degrees[i] < 50 }; const float y0 = c.pos.y;
        walk_for(p, &c, 0, 0, 60);
        if (degrees[i] < 50) CHECK(c.grounded && fabsf(c.pos.y - y0) < 1e-3f, "%.0f degrees: creeps %f", degrees[i], c.pos.y - y0);
        c = (capsule_state){ .pos = v3(3, terrain_height(t, 3, 4), 4), .grounded = degrees[i] < 50 };
        float top = c.pos.y; int air = 0;
        for (int k = 0; k < 120; k++) { walk_for(p, &c, 5 * cosf(a + (float)(k % 40 - 20) * 0.05f), 5 * sinf(a + (float)(k % 40 - 20) * 0.05f), 1); top = maxf(top, c.pos.y); air += !c.grounded; CHECK(c.pos.y >= terrain_height(t, c.pos.x, c.pos.z) - 1e-3f, "below"); }
        if (degrees[i] < 50) CHECK(top > y0 + g * 6 && !air, "%.0f degrees: climbed %f, air %d", degrees[i], top - y0, air);
        else CHECK(top < y0 + 0.05f, "%.0f degrees: climbed %f", degrees[i], top - y0);
        if (degrees[i] < 50) { for (int k = 0; k < 60; k++) { walk_for(p, &c, -5 * cosf(a), -5 * sinf(a), 1); air += !c.grounded; } CHECK(!air, "%.0f degrees: hops downhill, %d", degrees[i], air); }
        phys_destroy(p); free(t);
    }
}

/* The real map with 60000 random bodies: rays and overlaps against brute force, fuzz walks, timings. */
static void test_world(void) {
    terrain *t = calloc(1, sizeof *t); terrain_generate(t, 7, MAP_REGION, 0);
    phys *p = phys_create(t); rng r = rng_seed(99);
    static const char *const things[] = { "tree_pine_a", "rock_b", "boulder", "wall_wood", "stairs_wood", "house_ruin", "apartment_block", "factory_hall", "loot_crate", "bus_wreck", "doorway_wood", "overpass" };
    static u32 ids[PHYS_MAX_BODIES]; int n = 0;
    double a = now();
    for (; n < 60000; n++) {
        const int near = n % 30 == 0;                   /* a dense town in the middle */
        const float x = near ? rng_range(&r, -150, 150) : rng_range(&r, -2080, 2080), z = near ? rng_range(&r, -150, 150) : rng_range(&r, -2080, 2080);
        ids[n] = add(p, things[rng_below(&r, (u32)COUNT(things) - (near ? 5 : 0)) % COUNT(things)], (body_kind)(BODY_PROP + rng_below(&r, 3)), v3(x, terrain_height(t, x, z), z), rng_range(&r, -10, 10), rng_range(&r, 0.7f, 1.4f));
    }
    printf("add: %.2f us each\n", (now() - a) / n);
    for (int i = 0; i < 30000; i++) {                   /* churn */
        const u32 k = rng_below(&r, (u32)n); const phys_body b = *phys_get(p, ids[k]);
        if (i & 1) phys_move(p, ids[k], v3_add(b.pos, v3(rng_range(&r, -9, 9), 0, rng_range(&r, -9, 9))), b.yaw + 1);
        else { phys_remove(p, ids[k]); CHECK(!phys_get(p, ids[k]), "removed"); ids[k] = phys_add(p, (body_kind)b.kind, b.owner, b.pos, b.yaw, b.scale, b.boxes, b.box_count); }
    }
    for (int i = 0; i < 400; i++) {
        const float s = i & 1 ? 150 : 2100; const vec3 o0 = v3(rng_range(&r, -s, s), 0, rng_range(&r, -s, s));
        const vec3 o = v3(o0.x, terrain_height(t, o0.x, o0.z) + rng_range(&r, 0.5f, 30), o0.z), d = i % 9 == 0 ? v3(0, i & 1 ? -1 : 1, 0) : v3_norm(v3(rng_range(&r, -1, 1), rng_range(&r, -0.5f, 0.3f), rng_range(&r, -1, 1)));
        float best = 300; for (int k = 0; k < n; k++) best = reference_ray(phys_get(p, ids[k]), o, d, best);
        ray_hit h; const int got = phys_raycast(p, o, d, 300, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), PHYS_NONE, &h);
        CHECK(got == (best < 300) && (!got || fabsf(h.t - best) < 2e-3f + best * 2e-5f), "ray %d: %f, reference %f", i, got ? h.t : -1, best);
        /* Terrain: no sample along the ray may be under ground before the hit, and the hit lies on it. */
        const int ground_hit = phys_raycast(p, o, d, 1500, BODY_BIT(BODY_TERRAIN), PHYS_NONE, &h); const float end = ground_hit ? h.t : 1500;
        if (ground_hit) CHECK(fabsf(h.pos.y - terrain_height(t, h.pos.x, h.pos.z)) < 0.01f && v3_dot(h.normal, d) < 1e-3f, "terrain ray %d off by %f", i, h.pos.y - terrain_height(t, h.pos.x, h.pos.z));
        for (float q = 0; q < end - 0.05f; q += 0.31f) { const vec3 v = v3_mad(o, d, q); if (v.y < terrain_height(t, v.x, v.z) - 0.01f) { CHECK(0, "terrain ray %d went through at %f of %f", i, q, end); break; } }
        /* Spheres and overlaps. */
        static u32 found[4096]; const vec3 c = v3(o.x, o.y - 1, o.z); const float radius = rng_range(&r, 0.1f, 12);
        const int m = phys_sphere(p, c, radius, BODY_SOLID, found, COUNT(found)); int expect = 0;
        for (int k = 0; k < n; k++) expect += depth_of(phys_get(p, ids[k]), v3(c.x, c.y - radius, c.z), radius, 2 * radius) > 0;
        CHECK(abs(m - expect) <= expect / 200, "sphere %d found %d, reference %d", i, m, expect);
        const box probe = { { 0.5f, 0, 0 }, { rng_range(&r, 0.1f, 5), 1, rng_range(&r, 0.1f, 5) } }; const float yaw = rng_range(&r, 0, 6);
        const int q = phys_overlap(p, c, yaw, &probe, 1, BODY_SOLID, 0, found, COUNT(found));
        for (int k = 0; k < q; k++) for (int j = 0; j < k; j++) CHECK(found[k] != found[j], "found twice");
        for (int k = 0; k < 40; k++) {                  /* a point inside both proves an overlap */
            const vec3 in = v3_add(c, yaw_rotate(v3(0.5f + probe.half.x * rng_range(&r, -1, 1), rng_range(&r, -1, 1), probe.half.z * rng_range(&r, -1, 1)), yaw));
            u32 at[64]; const int hits = phys_sphere(p, in, 1e-4f, BODY_SOLID, at, 64);
            for (int j = 0; j < hits; j++) { int seen = 0; for (int e = 0; e < q; e++) seen |= found[e] == at[j]; CHECK(seen, "overlap missed a body"); }
        }
    }
    /* Fuzz walks: anywhere, any speed, jumping. */
    static u32 near[4096]; double spent = 0, slowest = 0; int moves = 0, stuck = 0;
    for (int w = 0; w < 260; w++) {
        const float s = w % 3 == 0 ? 140 : 2040;
        capsule_state c = { .pos = v3(rng_range(&r, -s, s), 0, rng_range(&r, -s, s)) };
        c.pos.y = terrain_height(t, c.pos.x, c.pos.z);
        while (phys_sphere(p, v3(c.pos.x, c.pos.y + 0.9f, c.pos.z), 1.3f, BODY_SOLID, near, 1)) c.pos.y += 2;   /* a free place, maybe a roof */
        vec3 go = { 0 }, start = c.pos;
        for (int i = 0; i < 300; i++) {
            if (i % 40 == 0) { const float yaw = rng_range(&r, 0, 2 * PI_F), speed = rng_below(&r, 6) ? rng_range(&r, 1, 8) : 60; go = v3(cosf(yaw) * speed, 0, sinf(yaw) * speed); }
            c.vel.x = go.x; c.vel.z = go.z; c.vel.y = maxf(c.vel.y - 20 * TICK, -55);
            if (c.grounded && rng_below(&r, 50) == 0) c.vel.y = 8;
            const vec3 before = c.pos;
            const double q = now(); phys_capsule_move(p, &c, RADIUS, HEIGHT, STEP, TICK, BODY_SOLID, PHYS_NONE); const double used = now() - q;
            spent += used; slowest = used > slowest ? used : slowest; moves++;
            CHECK(c.pos.y >= terrain_height(t, c.pos.x, c.pos.z) - 1e-3f, "walk %d tick %d: below the terrain", w, i);
            const int m = phys_sphere(p, v3(c.pos.x, c.pos.y + 0.9f, c.pos.z), 1.5f, BODY_SOLID, near, COUNT(near)); int bad = 0;
            for (int k = 0; k < m; k++) { const float d = depth_of(phys_get(p, near[k]), c.pos, RADIUS, HEIGHT); if (d > 6e-3f) { bad = 1; CHECK(0, "walk %d tick %d: %f inside %s", w, i, d, models[phys_get(p, near[k])->owner].id); } }
            CHECK(v3_dist(before, c.pos) < 4 && isfinite(c.pos.x + c.pos.y + c.vel.y), "walk %d tick %d: jumped %f", w, i, v3_dist(before, c.pos));
            if (bad) break;
        }
        stuck += v3_dist(start, c.pos) < 0.5f;
    }
    CHECK(stuck < 60, "%d of 260 walks went nowhere", stuck);
    printf("capsule: %.2f us mean, %.1f us slowest of %d, %d stuck\n", spent / moves, slowest, moves, stuck);

    /* Rays: at the body count and in the open. */
    for (int town = 0; town < 2; town++) {
        const float s = town ? 150 : 1900; float sum = 0; enum { RAYS = 40000 };
        static vec3 o[RAYS], d[RAYS];
        for (int i = 0; i < RAYS; i++) {
            do { const float x = rng_range(&r, -s, s), z = rng_range(&r, -s, s); o[i] = v3(x, terrain_height(t, x, z) + 1.7f, z); } while (phys_sphere(p, o[i], 0.3f, BODY_SOLID, near, 1));
            d[i] = v3_norm(v3(rng_range(&r, -1, 1), rng_range(&r, -0.1f, 0.2f), rng_range(&r, -1, 1))); }
        a = now(); for (int i = 0; i < RAYS; i++) { ray_hit h; if (phys_raycast(p, o[i], d[i], 100, BODY_SOLID, PHYS_NONE, &h)) sum += h.t; }
        printf("ray 100 m, %s: %.2f us (mean hit %.0f m)\n", town ? "town" : "wild", (now() - a) / RAYS, sum / RAYS);
        a = now(); for (int i = 0; i < RAYS; i++) { ray_hit h; if (phys_raycast(p, o[i], d[i], 100, BODY_BIT(BODY_TERRAIN), PHYS_NONE, &h)) sum += h.t; }
        printf("  terrain only: %.2f us\n", (now() - a) / RAYS);
    }
    int filled = n; while (phys_add(p, BODY_DROP, 0, v3(0, 0, 0), 0, 1, 0, 0) != PHYS_NONE) filled++;
    CHECK(filled == PHYS_MAX_BODIES, "capacity %d", filled);
    phys_destroy(p); free(t);
}

int main(void) {
    load_models();
    test_flat(); test_slopes(); test_world();
    printf("test_phys: %d failures\n", failures);
    return failures != 0;
}
