/* The dry country (MAP_DRY): what every seed has to give so that one can live there. A lake on a low plain, wadis with
 * pools, waterholes, green by the water, hills, mesas and dunes around, and a start by the water.
 * DRY_PICTURES=folder writes maps of seeds 1, 3 and 7 there: heights, ground, and places with roads and beds. */
#include "sim/content.h"
#include "world/plan.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static atomic_int failures;
#define CHECK(c, ...) do { if (!(c)) { if (atomic_fetch_add(&failures, 1) < 80) { printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static content con;
static const char *pictures;
enum { SEEDS = 20, WORKERS = 4, WALK_N = 1025, COARSE_N = 513, CELLS = TERRAIN_N * TERRAIN_N };
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static int sample_at(float x, float z) { return clampi((int)((z + WORLD_HALF) / TERRAIN_STEP + 0.5f), 0, TERRAIN_N - 1) * TERRAIN_N + clampi((int)((x + WORLD_HALF) / TERRAIN_STEP + 0.5f), 0, TERRAIN_N - 1); }
static int walk_at(float x, float z) { return (int)((z + WORLD_HALF) / 4 + 0.5f) * WALK_N + (int)((x + WORLD_HALF) / 4 + 0.5f); }
static ground heaviest(u32 s) { int best = 0; for (int i = 1; i < GROUND_COUNT; i++) if ((s >> 4 * i & 15) > (s >> 4 * best & 15)) best = i; return (ground)best; }

/* Where can one walk to from the start? Slopes under 42 degrees, wading up to 1.2 m: as test_world has it.
 * `out`: from where can one come to the start, when every way down is a way too and water carries? What is left is a pit.
 * Out of a pit one may also step aslant: a cleft that runs aslant between two tables is no pit. */
static u8 *walk(const terrain *t, const poi *start, int out) {
    u8 *seen = calloc(WALK_N * WALK_N, 1); int *queue = malloc(sizeof(int) * WALK_N * WALK_N), n = 0;
#define AT(c) terrain_height(t, (float)((c) % WALK_N) * 4 - WORLD_HALF, (float)((c) / WALK_N) * 4 - WORLD_HALF)
    const int first = walk_at(start->pos.x, start->pos.z);
    seen[first] = 1; queue[n++] = first;
    for (int i = 0; i < n; i++) {
        const int c = queue[i], x = c % WALK_N, z = c / WALK_N; const float h = AT(c);
        static const int step[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
        for (int k = 0; k < (out ? 8 : 4); k++) {
            const int nx = x + step[k][0], nz = z + step[k][1], o = nz * WALK_N + nx;
            if (nx < 0 || nz < 0 || nx >= WALK_N || nz >= WALK_N || seen[o]) continue;
            const float to = AT(o), mid = terrain_height(t, (float)(x + nx) * 2 - WORLD_HALF, (float)(z + nz) * 2 - WORLD_HALF);
            const int level = fabsf(mid - h) <= 1.8f && fabsf(to - mid) <= 1.8f;
            const float up = k < 4 ? 1.8f : 2.55f;
            if (out ? !(mid <= to + up && h <= mid + up) && !(to < 0 && h < 0) : to < -1.2f || !level) continue;
            seen[o] = 1; queue[n++] = o;
        }
    }
#undef AT
    free(queue); return seen;
}

/* Metres to the nearest of the marked squares of 8 m, for every square */
static float *spread(const u8 *mark) {
    float *d = malloc(sizeof(float) * COARSE_N * COARSE_N);
    for (int i = 0; i < COARSE_N * COARSE_N; i++) d[i] = mark[i] ? 0 : 1e9f;
    for (int pass = 0; pass < 2; pass++) for (int k = 0; k < COARSE_N * COARSE_N; k++) {
        const int i = pass ? COARSE_N * COARSE_N - 1 - k : k, x = i % COARSE_N, z = i / COARSE_N, s = pass ? 1 : -1;
        if (x + s >= 0 && x + s < COARSE_N) d[i] = minf(d[i], d[i + s] + 8);
        if (z + s < 0 || z + s >= COARSE_N) continue;
        d[i] = minf(d[i], d[i + s * COARSE_N] + 8);
        if (x > 0) d[i] = minf(d[i], d[i + s * COARSE_N - 1] + 11.32f);
        if (x < COARSE_N - 1) d[i] = minf(d[i], d[i + s * COARSE_N + 1] + 11.32f);
    }
    return d;
}
static float spread_at(const float *d, float x, float z) { return d[clampi((int)((z + WORLD_HALF) / 8 + 0.5f), 0, COARSE_N - 1) * COARSE_N + clampi((int)((x + WORLD_HALF) / 8 + 0.5f), 0, COARSE_N - 1)]; }

/* ---- pictures ---- */
static void put(u8 *img, int n, float span, float x, float z, int size, u32 rgb) {
    const int px = (int)((x + span / 2) * (float)n / span), pz = (int)((z + span / 2) * (float)n / span);
    for (int j = -size; j <= size; j++) for (int i = -size; i <= size; i++) if (px + i >= 0 && pz + j >= 0 && px + i < n && pz + j < n) {
        u8 *o = img + ((pz + j) * n + px + i) * 3; o[0] = (u8)(rgb >> 16); o[1] = (u8)(rgb >> 8); o[2] = (u8)rgb; }
}
static const u32 poi_rgb[POI_KIND_COUNT] = { 0xffffff, 0x00e0ff, 0x4060ff, 0xffa000, 0x303030, 0xa000c0, 0xff3030, 0xff80c0, 0xffff00, 0x00c000 };
/* kind 0: heights in colours of an atlas. 1: the ground as painted. 2: the same paler, with roads, beds, waterholes and places.
 * 3: 900 m around the start as painted, with every tree and bush that stands there */
static void picture(const terrain *t, const world_plan *p, const u8 *home, u64 seed, int kind) {
    static const float ground_rgb[GROUND_COUNT][3] = { { 222, 200, 140 }, { 186, 142, 98 }, { 104, 142, 62 }, { 70, 96, 50 }, { 128, 122, 116 }, { 240, 245, 250 }, { 92, 76, 54 }, { 60, 60, 66 } };
    static const float steps[][4] = { { 0, 150, 178, 110 }, { 6, 205, 196, 130 }, { 16, 214, 178, 112 }, { 40, 190, 136, 88 }, { 70, 150, 100, 72 }, { 110, 136, 124, 116 }, { 180, 236, 236, 236 } };
    enum { N = 1024 }; u8 *img = malloc(N * N * 3); const float span = kind == 3 ? 900 : 2 * WORLD_HALF; const vec3 light = v3_norm(v3(-1, 1.1f, -1));
    const float mx = kind == 3 ? p->pois[0].pos.x : 0, mz = kind == 3 ? p->pois[0].pos.z : 0;
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        const float wx = ((float)x + 0.5f) * span / N - span / 2 + mx, wz = ((float)y + 0.5f) * span / N - span / 2 + mz, h = terrain_height(t, wx, wz); float c[3] = { 0 };
        const u32 s = t->splat[sample_at(wx, wz)];
        if (kind) { for (int k = 0; k < 3; k++) for (int i = 0; i < GROUND_COUNT; i++) c[k] += (float)(s >> 4 * i & 15) / 15 * ground_rgb[i][k]; }
        else { int i = 0; while (i < (int)COUNT(steps) - 2 && h > steps[i + 1][0]) i++;
            const float f = clampf((h - steps[i][0]) / (steps[i + 1][0] - steps[i][0]), 0, 1); for (int k = 0; k < 3; k++) c[k] = lerpf(steps[i][k + 1], steps[i + 1][k + 1], f); }
        const float shade = clampf(0.3f + 0.9f * v3_dot(terrain_normal(t, wx, wz), light), 0.15f, 1.3f), wet = h < 0 ? clampf(0.6f - h * 0.1f, 0, 0.95f) : 0;
        static const float water[3] = { 30, 90, 190 };
        for (int k = 0; k < 3; k++) { float v = lerpf(c[k] * shade, water[k], wet); if (kind == 2) v = v * 0.6f + 100; img[(y * N + x) * 3 + k] = (u8)clampf(v, 0, 255); }
        if (kind == 2 && (s >> 28) > 5) put(img, N, span, wx, wz, 0, 0x402010);
    }
    if (kind == 3) {
        static _Thread_local decor list[512];
        for (float z0 = floorf((mz - span / 2) / DECOR_CELL) * DECOR_CELL; z0 < mz + span / 2; z0 += DECOR_CELL) for (float x0 = floorf((mx - span / 2) / DECOR_CELL) * DECOR_CELL; x0 < mx + span / 2; x0 += DECOR_CELL)
            for (int set = 0; set < 3; set++) { const int n = world_decor(t, x0, z0, DECOR_CELL, set, list, COUNT(list)); for (int i = 0; i < n; i++) put(img, N, span, list[i].pos.x - mx, list[i].pos.z - mz, set == DECOR_SMALL ? 0 : 1, set == DECOR_TREES ? 0x103008 : set == DECOR_TALL ? 0x3a6a20 : list[i].kind == DECOR_STONES ? 0x707070 : 0x5a8030); }
    }
    if (kind == 2) {
        for (int i = 0; i < WALK_N * WALK_N; i++) if (!home[i] && i % WALK_N > 5 && i / WALK_N > 5 && i % WALK_N < WALK_N - 6 && i / WALK_N < WALK_N - 6) put(img, N, span, (float)(i % WALK_N) * 4 - WORLD_HALF, (float)(i / WALK_N) * 4 - WORLD_HALF, 0, 0xff00ff);    /* pits */
        for (int r = 0; r < p->rivers; r++) for (int i = 0; i + 1 < p->river_count[r]; i++) for (int k = 0; k < 8; k++) {
            const path_point *v = p->river_points[r] + i; const float f = (float)k / 8;
            put(img, N, span, lerpf(v[0].x, v[1].x, f), lerpf(v[0].z, v[1].z, f), 0, lerpf(v[0].y, v[1].y, f) < 0 ? 0x0030ff : 0xe07000);
        }
        for (int i = 0; i < p->pan_count; i++) put(img, N, span, p->pans[i].x, p->pans[i].z, 2, 0x0030ff);
        for (int i = 0; i < p->poi_count; i++) for (int k = 0; k < 128; k++) {
            const float a = (float)k * (2 * PI_F / 128); const poi *o = p->pois + i;
            put(img, N, span, o->pos.x + o->radius * cosf(a), o->pos.z + o->radius * sinf(a), 1, 0x000000); put(img, N, span, o->pos.x, o->pos.z, 4, poi_rgb[o->kind]);
        }
    }
    char name[600]; snprintf(name, sizeof name, "%s/dry_%llu_%d_%s.ppm", pictures, (unsigned long long)seed, t->gen, kind == 0 ? "height" : kind == 1 ? "ground" : kind == 2 ? "places" : "start");
    FILE *f = fopen(name, "wb"); if (f) { fprintf(f, "P6 %d %d 255\n", N, N); fwrite(img, 3, N * N, f); fclose(f); } else printf("cannot write %s\n", name);
    free(img);
}

/* ---- one seed ---- */
/* Places in a hillside where a cave could open, no two within 80 m: 8 m of rise and more at 22 to 40 degrees, on foot
 * to be reached, off yards and roads */
static int hillsides(const terrain *t, const world_plan *p, const u8 *seen) {
    static _Thread_local vec3 found[4096]; int n = 0;
    for (float z = -WORLD_HALF + 200; z < WORLD_HALF - 200; z += 8) for (float x = -WORLD_HALF + 200; x < WORLD_HALF - 200 && n < 4096; x += 8) {
        const vec3 up = terrain_normal(t, x, z);
        if (up.y > 0.95f || !seen[walk_at(x, z)] || (t->splat[sample_at(x, z)] >> 28) > 1) continue;
        const float flat = sqrtf(1 - up.y * up.y), dx = -up.x / flat, dz = -up.z / flat, h = terrain_height(t, x, z);
        int fits = h > 1;
        for (int k = 1; k <= 5 && fits; k++) { const float rise = terrain_height(t, x + dx * 4 * (float)k, z + dz * 4 * (float)k) - h; fits = rise > 4 * (float)k * 0.3f && rise < 4 * (float)k * 0.95f; }
        const float rise = terrain_height(t, x + dx * 20, z + dz * 20) - h;
        fits &= rise > 20 * 0.404f && rise < 20 * 0.839f;
        for (int i = 0; i < p->poi_count && fits; i++) fits = hypotf(p->pois[i].pos.x - x, p->pois[i].pos.z - z) > p->pois[i].radius + 25;
        for (int i = 0; i < n && fits; i++) fits = hypotf(found[i].x - x, found[i].z - z) > 80;
        if (fits) found[n++] = v3(x, h, z);
    }
    return n;
}
typedef struct water { int samples, kind; float deepest; } water;   /* kind: 0 a stray, 1 the lake with the wet reaches, 2 a pool in a bed, 3 a waterhole */
static void check_seed(u64 seed, int gen, terrain *t, terrain *again) {
    const unsigned long long id = seed;
    const double t0 = now();
    terrain_generate(t, seed, MAP_DRY, gen);
    const double took = now() - t0;
    if (seed <= 5) {        /* the same again, in rows from the far end */
        for (int part = 7; part >= 0; part--) terrain_rows(again, seed, MAP_DRY, gen, part * TERRAIN_N / 8, (part + 1) * TERRAIN_N / 8);
        terrain_finish(again);
        CHECK(!memcmp(t, again, sizeof *t), "seed %llu: a second run in rows from the far end gives another country", id);
    }
    CHECK(t->map == MAP_DRY && t->seed == seed, "seed %llu: map %d", id, t->map);
    world_plan *p = plan_create(seed, MAP_DRY, gen);
    const dry_land *l = &p->land;

    /* All one biome; the lands by their heights */
    long low = 0, share[GROUND_COUNT] = { 0 }, land = 0, tops = 0; float top = -1e9f, bottom = 1e9f, hill = -1e9f, mesa = -1e9f, ridge = -1e9f;
    float flat_lo[2] = { 1e9f, 1e9f }, flat_hi[2] = { -1e9f, -1e9f }; long flat_all[2] = { 0 }, flat_sand[2] = { 0 };
    for (int i = 0; i < CELLS; i++) {
        const u32 s = t->splat[i]; int sum = 0; for (int k = 0; k < 8; k++) sum += (int)(s >> 4 * k & 15);
        if (sum != 15 || t->biome[i] != BIOME_SAVANNA || !isfinite(t->height[i])) { CHECK(0, "seed %llu, sample %d: weights %d, biome %d", id, i, sum, t->biome[i]); break; }
        const int sx = i % TERRAIN_N, sz = i / TERRAIN_N; const float x = (float)sx * 2 - WORLD_HALF, z = (float)sz * 2 - WORLD_HALF, h = t->height[i];
        bottom = minf(bottom, h); low += h > 0.3f && h < 7;
        if (h >= 0) { land++; share[heaviest(s)]++; }
        if (mini(mini(sx, sz), mini(TERRAIN_N - 1 - sx, TERRAIN_N - 1 - sz)) < 80) continue;   /* the rim */
        top = maxf(top, h);
        const float hx = x - l->hill_x, hz = z - l->hill_z;
        if (fabsf(hx * l->hill_c + hz * l->hill_s) < l->hill_len && fabsf(hz * l->hill_c - hx * l->hill_s) < 430) hill = maxf(hill, h);
        if (hypotf(x - l->mesa_x, z - l->mesa_z) < l->mesa_r) { mesa = maxf(mesa, h); tops += h > 50; }
        const float rx = x - l->ridge_x, rz = z - l->ridge_z;
        if (fabsf(rx * l->ridge_c + rz * l->ridge_s) < l->ridge_len && fabsf(rz * l->ridge_c - rx * l->ridge_s) < 190) ridge = maxf(ridge, h);
        for (int k = 0; k < l->flats; k++) if (hypotf(x - l->flat_x[k], z - l->flat_z[k]) < l->flat_r[k] * 0.4f) {
            flat_lo[k] = minf(flat_lo[k], h); flat_hi[k] = maxf(flat_hi[k], h); flat_all[k]++; flat_sand[k] += heaviest(s) == GROUND_SAND;
        }
    }
    /* Landmarks out in the land between: a lower back of rock, and a pan or two of pale sand, level and all sand */
    CHECK(ridge > 38 && ridge < hill - 15, "seed %llu: the lower back rises to %.1f m, the hills to %.1f", id, ridge, hill);
    CHECK(l->flats >= 1, "seed %llu: no pan of sand", id);
    for (int k = 0; k < l->flats; k++) CHECK(flat_hi[k] - flat_lo[k] < 2.5f && flat_lo[k] > 8 && flat_sand[k] * 10 > flat_all[k] * 8, "seed %llu: the pan of sand at %.0f %.0f lies from %.1f to %.1f m, %ld of %ld sand", id, l->flat_x[k], l->flat_z[k], flat_lo[k], flat_hi[k], flat_sand[k], flat_all[k]);
    CHECK(bottom > -6 && bottom < -3.5f && hill > 80 && hill < 160 && top < 165 && mesa > 60, "seed %llu: heights from %.1f, hills to %.1f, mesas to %.1f, the highest %.1f", id, bottom, hill, mesa, top);
    CHECK(tops * 4 > 40000, "seed %llu: the mesas' tops have %ld m2", id, tops * 4);
    const float plain = 100.f * (float)low / CELLS;
    CHECK(plain > 5 && plain < 25, "seed %llu: %.1f %% of the map lies low", id, plain);

    /* Waters: every stretch below the water plane is the lake, a pool in a bed or a waterhole */
    int *label = malloc(sizeof(int) * CELLS), *stack = malloc(sizeof(int) * CELLS), count = 0;
    water *waters = calloc(4096, sizeof *waters);
    for (int i = 0; i < CELLS; i++) label[i] = -1;
    for (int i = 0; i < CELLS; i++) {
        if (t->height[i] >= 0 || label[i] >= 0 || count == 4096) continue;
        int n = 0; stack[n++] = i; label[i] = count; water *w = waters + count;
        w->deepest = 0;
        while (n) {
            const int c = stack[--n], x = c % TERRAIN_N; w->samples++; w->deepest = minf(w->deepest, t->height[c]);
            const int next[4] = { x ? c - 1 : -1, x < TERRAIN_N - 1 ? c + 1 : -1, c - TERRAIN_N, c + TERRAIN_N };
            for (int k = 0; k < 4; k++) if (next[k] >= 0 && next[k] < CELLS && label[next[k]] < 0 && t->height[next[k]] < 0) { label[next[k]] = count; stack[n++] = next[k]; }
        }
        count++;
    }
    const int lake = label[sample_at(l->lake_x, l->lake_z)];
    CHECK(lake >= 0, "seed %llu: no water in the middle of the lake", id);
    if (lake >= 0) waters[lake].kind = 1;
    int pans = 0, pools = 0, wet_beds = 0, strays = 0, big = 0; float steepest = 0;
    for (int i = 0; i < p->pan_count; i++) {
        const path_point *o = p->pans + i; const int at = label[sample_at(o->x, o->z)];
        CHECK(at >= 0 && at != lake && !waters[at].kind, "seed %llu: the waterhole at %.0f %.0f is dry or not by itself", id, o->x, o->z);
        if (at < 0) continue;
        waters[at].kind = 3; pans++;
        const float area = (float)waters[at].samples * 4, deep = t->height[sample_at(o->x, o->z)];
        CHECK(area > 200 && area < 6500 && deep < -1.1f && deep > -2.7f, "seed %llu: the waterhole at %.0f %.0f has %.0f m2 and is %.1f m deep", id, o->x, o->z, area, deep);
        /* Banks of at most 12 degrees: a waterhole and no crater */
        for (float z = o->z - o->w - 16; z <= o->z + o->w + 16; z += 2) for (float x = o->x - o->w - 16; x <= o->x + o->w + 16; x += 2) {
            const int c = sample_at(x, z); const float gx = (t->height[c + 1] - t->height[c - 1]) / 4, gz = (t->height[c + TERRAIN_N] - t->height[c - TERRAIN_N]) / 4;
            if (hypotf(x - o->x, z - o->z) < o->w + 16) steepest = maxf(steepest, hypotf(gx, gz));
        }
        const float around = terrain_height(t, o->x + 70, o->z) + terrain_height(t, o->x - 70, o->z) + terrain_height(t, o->x, o->z + 70) + terrain_height(t, o->x, o->z - 70);
        CHECK(around / 4 < 6.5f, "seed %llu: the waterhole at %.0f %.0f lies in ground of %.1f m", id, o->x, o->z, around / 4);
    }
    CHECK(steepest < 0.2126f + 0.02f, "seed %llu: a waterhole has a bank of %.1f degrees", id, atanf(steepest) * 180 / PI_F);
    float wet_all = 0, dry_all = 0;
    for (int r = 0; r < p->rivers; r++) {
        float dry = 0, wet = 0, all = 0;
        for (int i = 0; i + 1 < p->river_count[r]; i++) {
            const path_point *v = p->river_points[r] + i; const float len = hypotf(v[1].x - v[0].x, v[1].z - v[0].z);
            all += len;
            if (v->y < 0) { wet += len; wet_beds += label[sample_at(v->x, v->z)] == lake; }
            else if (v->y < 1.6f) dry += len;
            /* a bed one can walk: where it is dry it lies above the water. Not beside a pool or where it joins a wet bed */
            int beside = 0;
            for (int q = 0; q < p->rivers && !beside; q++) for (int k = 0; k < p->river_count[q] && !beside; k++) { const path_point *o = p->river_points[q] + k; beside = o->y < 0 && hypotf(o->x - v->x, o->z - v->z) < 45; }
            if (!beside) CHECK(terrain_height(t, v->x, v->z) > 0.1f, "seed %llu: the dry bed at %.0f %.0f is under water", id, v->x, v->z);
        }
        CHECK(all > 140, "seed %llu, bed %d: %.0f m long, %.0f m wet, %.0f m dry and low", id, r, all, wet, dry);
        wet_all += wet; dry_all += dry;
    }
    CHECK(wet_all > 150 && wet_all < 3000 && dry_all > wet_all, "seed %llu: %.0f m of bed hold water, %.0f m are dry and low", id, wet_all, dry_all);
    /* What lies in a bed that holds water is a pool, or a piece of a wet reach behind a ford */
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i < p->river_count[r]; i++) {
        const path_point *v = p->river_points[r] + i;
        if (v->y < 0) for (float z = v->z - v->w - 10; z <= v->z + v->w + 10; z += 2) for (float x = v->x - v->w - 10; x <= v->x + v->w + 10; x += 2) { const int at = label[sample_at(x, z)]; if (at >= 0 && !waters[at].kind) waters[at].kind = 2; }
    }
    for (int i = 0; i < count; i++) { const water *w = waters + i; strays += !w->kind && w->samples > 2; pools += w->kind == 2; big += w->samples >= 25; }
    for (int i = 0; i < CELLS && strays; i++) if (label[i] >= 0 && !waters[label[i]].kind && waters[label[i]].samples > 2) { printf("seed %llu: a stray water of %d samples at %.0f %.0f\n", id, waters[label[i]].samples, (float)(i % TERRAIN_N) * 2 - WORLD_HALF, (float)(i / TERRAIN_N) * 2 - WORLD_HALF); waters[label[i]].kind = 4; }
    const float lake_ha = lake >= 0 ? (float)waters[lake].samples * 4 / 10000 : 0;
    CHECK(p->rivers >= 5 && wet_beds >= 3 && pans >= 6 && big >= 12 && !strays, "seed %llu: %d beds, %d waterholes, %d pools, %d waters of 100 m2 and more, %d strays", id, p->rivers, pans, pools, big, strays);
    CHECK(lake_ha > 3 && lake_ha < 14, "seed %llu: the lake with its wet beds has %.1f ha", id, lake_ha);

    /* Water within 400 m on the plain; grass is where water is, or was */
    u8 *mark = calloc(COARSE_N * COARSE_N, 1), *beds = calloc(COARSE_N * COARSE_N, 1);
    for (int i = 0; i < CELLS; i++) if (t->height[i] < 0) { const int at = (i / TERRAIN_N + 2) / 4 * COARSE_N + (i % TERRAIN_N + 2) / 4; mark[at] = beds[at] = 1; }
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i < p->river_count[r]; i++) beds[clampi((int)((p->river_points[r][i].z + WORLD_HALF) / 8 + 0.5f), 0, COARSE_N - 1) * COARSE_N + clampi((int)((p->river_points[r][i].x + WORLD_HALF) / 8 + 0.5f), 0, COARSE_N - 1)] = 1;
    float *to_water = spread(mark), *to_bed = spread(beds), furthest = 0, far_x = 0, far_z = 0; long grass_near = 0, plain_cells = 0, plain_right = 0;
    for (int c = 0; c < PLAN_CELLS; c++) {
        if (p->zone[c] != ZONE_PLAIN) continue;
        const float x = (float)(c % PLAN_N) * PLAN_STEP - WORLD_HALF, z = (float)(c / PLAN_N) * PLAN_STEP - WORLD_HALF, h = terrain_height(t, x, z);
        plain_cells++; plain_right += h < 6.5f;
        if (p->h[c] < 5.5f && spread_at(to_water, x, z) > furthest) { furthest = spread_at(to_water, x, z); far_x = x; far_z = z; }     /* as the land lies, not a bed cut into higher ground */
    }
    CHECK(furthest <= 400, "seed %llu: at %.0f %.0f on the plain water is %.0f m away", id, far_x, far_z, furthest);
    CHECK(plain_cells > 3000 && plain_right > plain_cells * 6 / 10, "seed %llu: the plain has %ld cells, %ld of them below 6.5 m", id, plain_cells, plain_right);
    for (int i = 0; i < CELLS; i++) if (t->height[i] >= 0 && heaviest(t->splat[i]) == GROUND_GRASS) grass_near += spread_at(to_bed, (float)(i % TERRAIN_N) * 2 - WORLD_HALF, (float)(i / TERRAIN_N) * 2 - WORLD_HALF) <= 80;
    const float grass = 100.f * (float)share[GROUND_GRASS] / (float)land, near = 100.f * (float)grass_near / (float)maxi((int)share[GROUND_GRASS], 1);
    CHECK(grass > 3.5f && grass < 25 && near > 35, "seed %llu: %.1f %% of the land is grass, %.0f %% of that within 80 m of water or a bed", id, grass, near);
    CHECK(share[GROUND_SAND] > land / 12 && share[GROUND_DUST] > land / 6 && share[GROUND_ROCK] > land / 40 && share[GROUND_MUD] > 0 && !share[GROUND_SNOW], "seed %llu: sand %ld dust %ld rock %ld mud %ld snow %ld of %ld", id, share[GROUND_SAND], share[GROUND_DUST], share[GROUND_ROCK], share[GROUND_MUD], share[GROUND_SNOW], land);

    /* Places */
    poi pois[MAX_POIS]; const int n = terrain_pois(t, pois);
    CHECK(n >= 24 && pois[0].kind == POI_START && pois[1].kind == POI_CLIMATE_STATION, "seed %llu: %d pois", id, n);
    int kinds = 0, in_land[ZONE_COUNT] = { 0 };
    u8 *seen = walk(t, pois, 0);
    for (int i = 0; i < n; i++) {
        const poi *o = pois + i; kinds |= 1 << o->kind;
        const int zone = p->zone[(int)((o->pos.z + WORLD_HALF) / PLAN_STEP + 0.5f) * PLAN_N + (int)((o->pos.x + WORLD_HALF) / PLAN_STEP + 0.5f)];
        in_land[zone]++;
        CHECK(o->biome == BIOME_SAVANNA && o->pos.y > 0.4f && fabsf(o->pos.x) < WORLD_HALF - 200 && fabsf(o->pos.z) < WORLD_HALF - 200, "seed %llu: %s at %.0f %.0f, height %.1f", id, poi_names[o->kind], o->pos.x, o->pos.z, o->pos.y);
        for (int k = 0; k < 32; k++) {
            const float an = (float)k * 0.196f, r = o->radius * 0.8f * (float)(k % 4 + 1) / 4, h = terrain_height(t, o->pos.x + r * cosf(an), o->pos.z + r * sinf(an));
            CHECK(h > 0.3f && fabsf(h - o->pos.y) < 0.6f, "seed %llu: the yard of %s at %.0f %.0f is wet or not flat: %.1f", id, poi_names[o->kind], o->pos.x, o->pos.z, h);
        }
        for (int k = 0; k < i; k++) CHECK(v3_dist(o->pos, pois[k].pos) > o->radius + pois[k].radius + 5, "seed %llu: %s and %s overlap", id, poi_names[o->kind], poi_names[pois[k].kind]);
        CHECK(seen[walk_at(o->pos.x, o->pos.z)], "seed %llu: no way on foot to %s at %.0f %.0f", id, poi_names[o->kind], o->pos.x, o->pos.z);
        if (o->kind == POI_CAMP) CHECK(v3_dist(o->pos, pois[0].pos) > 500, "seed %llu: a camp %.0f m from the start", id, v3_dist(o->pos, pois[0].pos));
        if (o->kind == POI_DROWNED_BLOCK) CHECK(spread_at(to_water, o->pos.x, o->pos.z) < o->radius + 170 && o->pos.y < 1.3f, "seed %llu: a block of the drowned town %.0f m from water at %.1f m", id, spread_at(to_water, o->pos.x, o->pos.z), o->pos.y);
        if (o->kind == POI_CRASH_SITE && i < 12) CHECK(zone == ZONE_DUNES, "seed %llu: the first crash site lies in land %d", id, zone);
        if (o->kind == POI_BUNKER && i < 12) CHECK(zone == ZONE_MESA, "seed %llu: the first bunker lies in land %d", id, zone);
    }
    CHECK(kinds == (1 << POI_KIND_COUNT) - 1, "seed %llu: kinds %x", id, kinds);
    CHECK(in_land[ZONE_PLAIN] >= 4 && in_land[ZONE_DUNES] >= 1 && in_land[ZONE_MESA] >= 1 && in_land[ZONE_HILLS] >= 2 && in_land[ZONE_BETWEEN] >= 5, "seed %llu: places by land: %d %d %d %d %d", id, in_land[ZONE_PLAIN], in_land[ZONE_DUNES], in_land[ZONE_MESA], in_land[ZONE_HILLS], in_land[ZONE_BETWEEN]);
    CHECK(pois[1].pos.y > 50, "seed %llu: the climate station stands at %.1f m", id, pois[1].pos.y);
    /* Nobody walks out of the map, and nobody is caught in a pit */
    int out = 0, pits = 0;
    for (int i = 0; i < WALK_N; i++) out += seen[i] + seen[i * WALK_N] + seen[(WALK_N - 1) * WALK_N + i] + seen[i * WALK_N + WALK_N - 1];
    CHECK(!out, "seed %llu: the edge can be reached at %d places", id, out);
    u8 *home = walk(t, pois, 1);
    for (int i = 0; i < WALK_N * WALK_N; i++) pits += !home[i] && mini(mini(i % WALK_N, i / WALK_N), mini(WALK_N - 1 - i % WALK_N, WALK_N - 1 - i / WALK_N)) > 5;   /* nobody stands on the rim */
    CHECK(!pits, "seed %llu: %d places of 16 m2 from where nobody comes back", id, pits);
    for (int i = 0, told = 0; i < WALK_N * WALK_N && pits && told < 3; i++) if (!home[i] && mini(mini(i % WALK_N, i / WALK_N), mini(WALK_N - 1 - i % WALK_N, WALK_N - 1 - i / WALK_N)) > 5) {
        printf("seed %llu: nobody comes back from %.0f %.0f\n", id, (float)(i % WALK_N) * (2 * WORLD_HALF / (WALK_N - 1)) - WORLD_HALF, (float)(i / WALK_N) * (2 * WORLD_HALF / (WALK_N - 1)) - WORLD_HALF); told++;
    }
    /* The start: water to drink in sight, and level ground for a house next to it */
    float drink = 1e9f; int level = 0;
    for (float x = -120; x <= 120; x += 2) for (float z = -120; z <= 120; z += 2) if (terrain_height(t, pois[0].pos.x + x, pois[0].pos.z + z) < -0.3f) drink = minf(drink, hypotf(x, z));
    for (float x = -100; x <= 80 && !level; x += 10) for (float z = -100; z <= 80 && !level; z += 10) {
        if (hypotf(x + 10, z + 10) < pois[0].radius + 16) continue;
        float lo = 1e9f, hi = -1e9f; int road = 0;
        for (int j = 0; j <= 10; j++) for (int i = 0; i <= 10; i++) { const int c = sample_at(pois[0].pos.x + x + (float)i * 2, pois[0].pos.z + z + (float)j * 2); lo = minf(lo, t->height[c]); hi = maxf(hi, t->height[c]); road |= (t->splat[c] >> 28) > 3; }
        level = lo > 0.6f && hi - lo < 2 && !road;
    }
    CHECK(drink <= 110 && drink > 35 && level && p->zone[(int)((pois[0].pos.z + WORLD_HALF) / PLAN_STEP + 0.5f) * PLAN_N + (int)((pois[0].pos.x + WORLD_HALF) / PLAN_STEP + 0.5f)] == ZONE_PLAIN,
          "seed %llu: from the start the nearest water is %.0f m away, level ground for a house: %d", id, drink, level);
    /* The later way to make it has hills to notice, and sides enough to open caves in */
    const int sides = hillsides(t, p, seen);
    CHECK(gen < 1 || sides >= 40, "seed %llu: only %d hillsides for a cave", id, sides);
    printf("dry seed %2llu, way %d: %3d hillsides, %4.0f ms, lake %4.1f ha, %2d beds, %2d pools, %2d waterholes, %2d waters, low %4.1f %%, hills %5.1f m, back %4.1f m, %d sand pans, mesa tops %4.1f ha, grass %4.1f %% (%2.0f %% by water), furthest water on the plain %3.0f m, %d places, %d pits\n",
           id, gen, sides, took, lake_ha, p->rivers, pools, pans, big, plain, hill, ridge, l->flats, (float)tops * 4 / 10000, grass, near, furthest, n, pits);
    if (pictures && (seed == 1 || seed == 3 || seed == 7)) for (int k = 0; k < 4; k++) picture(t, p, home, seed, k);
    free(seen); free(home); free(label); free(stack); free(waters); free(mark); free(beds); free(to_water); free(to_bed); free(p);
}

typedef struct job { atomic_int *next; int first, last; } job;     /* every seed in both ways to make it */
static void *worker(void *arg) {
    const job *j = arg;
    terrain *t = calloc(1, sizeof *t), *again = calloc(1, sizeof *again);
    if (!t || !again) { printf("out of memory\n"); exit(1); }
    for (int k; (k = atomic_fetch_add(j->next, 1)) < (j->last - j->first + 1) * (WORLD_GEN + 1);) check_seed((u64)(j->first + k / (WORLD_GEN + 1)), k % (WORLD_GEN + 1), t, again);
    free(t); free(again);
    return 0;
}

/* What is set down in the country: enough of everything, nothing in the water, wood and the first tools at the start */
static void check_layout(u64 seed, int gen) {
    const unsigned long long id = seed;
    terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l), *twice = calloc(1, sizeof *twice);
    terrain_generate(t, seed, MAP_DRY, gen); world_populate(l, t, &con); world_populate(twice, t, &con);
    CHECK(!memcmp(l, twice, sizeof *l), "seed %llu: the layout comes out differently the second time", id);
    int trees = 0, wood = 0;
    for (int i = 0; i < l->node_count; i++) {
        const node_spawn *s = l->nodes + i; const node_def *d = con.nodes + s->type;
        CHECK(s->type < con.node_count && fabsf(s->pos.x) < WORLD_HALF && fabsf(s->pos.z) < WORLD_HALF && s->scale > 0, "seed %llu: node %d", id, i);
        if (d->min_height >= 0) CHECK(terrain_height(t, s->pos.x, s->pos.z) > 0, "seed %llu: %s in the water", id, d->id);
        if (d->pickup || d->tool != TOOL_CHOP) continue;
        trees++; wood += hypotf(s->pos.x - l->pois[0].pos.x, s->pos.z - l->pois[0].pos.z) < 150;
    }
    printf("dry seed %llu: %d pois, %d props, %d loot, %d nodes: %d trees, %d of them within 150 m of the start, %d from the bushes\n", id, l->poi_count, l->prop_count, l->loot_count, l->node_count, trees, wood, l->wood_count);
    CHECK(l->prop_count > 2000 && l->prop_count < MAX_PROPS && l->loot_count > 150 && l->loot_count < MAX_LOOT && l->node_count > 8000 && l->node_count < MAX_NODES * 3 / 4, "seed %llu: %d props, %d loot, %d nodes", id, l->prop_count, l->loot_count, l->node_count);
    /* Sparse: a country of thorn trees has fewer than the old map's desert and forest between them */
    CHECK(wood >= 8 && l->wood_count > 1500 && l->wood_count < 20000, "seed %llu: %d trees by the start, %d that grew from bushes", id, wood, l->wood_count);
    poi again[MAX_POIS]; const int n = terrain_pois(t, again);
    CHECK(n == l->poi_count && !memcmp(again, l->pois, sizeof(poi) * (size_t)n), "seed %llu: terrain_pois and world_populate disagree", id);
    for (int i = 0; i < l->loot_count; i++) CHECK(l->loot[i].pos.y > 0.3f, "seed %llu: loot at height %.1f", id, l->loot[i].pos.y);
    static const char *const first[] = { "stick", "stone", "fiber", "flint" };
    static const int enough[] = { 12, 12, 12, 3 };
    for (int k = 0; k < 4; k++) {
        const int item = content_find_item(&con, first[k]); int lies = 0; float nearest = 1e9f;
        for (int i = 0; i < l->node_count; i++) {
            const node_def *d = con.nodes + l->nodes[i].type; const float off = hypotf(l->nodes[i].pos.x - l->pois[0].pos.x, l->nodes[i].pos.z - l->pois[0].pos.z);
            if (!d->pickup || off > 40) continue;
            for (int q = 0; q < 3; q++) if (d->finish[q].count && d->finish[q].item == item) { lies += d->finish[q].count; nearest = minf(nearest, off); }
        }
        CHECK(lies >= enough[k] && nearest < 16, "seed %llu, start: %d %s within 40 m, the nearest at %.0f m", id, lies, first[k], nearest);
    }
    for (int i = 0; i < l->poi_count; i++) {
        int props = 0, loot = 0;
        for (int k = 0; k < l->prop_count; k++) props += l->props[k].poi == i;
        for (int k = 0; k < l->loot_count; k++) loot += l->loot[k].poi == i;
        CHECK(props >= 8 && loot >= 3, "seed %llu: %s at %.0f %.0f: %d props, %d loot", id, poi_names[l->pois[i].kind], l->pois[i].pos.x, l->pois[i].pos.z, props, loot);
    }
    /* Thorn trees and bushes to look at: thick in the green by the water, thin on the dust, none on the dunes */
    static decor list[512]; long on[GROUND_COUNT] = { 0 }, squares[GROUND_COUNT] = { 0 };
    for (float z0 = -1536; z0 < 1536; z0 += DECOR_CELL) for (float x0 = -1536; x0 < 1536; x0 += DECOR_CELL) {
        for (int i = 0; i < 2; i++) { const int m = world_decor(t, x0, z0, DECOR_CELL, i ? DECOR_TREES : DECOR_TALL, list, COUNT(list)); for (int q = 0; q < m; q++) on[terrain_ground(t, list[q].pos.x, list[q].pos.z)]++; }
        for (float z = z0 + 4; z < z0 + DECOR_CELL; z += 8) for (float x = x0 + 4; x < x0 + DECOR_CELL; x += 8) if (terrain_height(t, x, z) > 0.4f) squares[terrain_ground(t, x, z)]++;
    }
    const float green = (float)on[GROUND_GRASS] / (float)maxi((int)squares[GROUND_GRASS], 1), dust = (float)on[GROUND_DUST] / (float)maxi((int)squares[GROUND_DUST], 1), dune = (float)on[GROUND_SAND] / (float)maxi((int)squares[GROUND_SAND], 1);
    printf("   trees and bushes to 64 m2: %.2f on grass, %.2f on dust, %.2f on sand\n", green, dust, dune);
    CHECK(green > 3 * dust && dust > 0.01f && dune < dust, "seed %llu: trees and bushes to 64 m2: %.2f on grass, %.2f on dust, %.2f on sand", id, green, dust, dune);
    free(t); free(l); free(twice);
}

/* Nobody freezes or burns in the savanna in clear weather, whatever the season and the hour */
static void test_climate(void) {
    const weather clear = { .cloud = 0.12f, .intensity = 1, .map = MAP_DRY };
    float low = 1e9f, high = -1e9f;
    for (double s = 0; s < 4.0 * DAY_SECONDS * SEASON_DAYS; s += 60) { const float v = air_temperature(&clear, BIOME_SAVANNA, s, 10); low = minf(low, v); high = maxf(high, v); }
    CHECK(low > 12 && high < 34, "the savanna has %.1f to %.1f degrees", low, high);
    CHECK(biome_toxicity(&clear, BIOME_SAVANNA, 5) == 0 && biome_radiation(BIOME_SAVANNA) == 0, "the savanna's air is not clean");
    CHECK(!strcmp(biome_names[BIOME_SAVANNA], "Dry Savanna") && !strcmp(map_ids[MAP_DRY], "dry") && !strcmp(map_ids[MAP_REGION], "region") && map_names[MAP_DRY][0] && map_names[MAP_REGION][0], "names");
}

/* No arguments: all of it. One seed, or a first and a last: only those, with their layouts */
int main(int argc, char **argv) {
    if (content_load(&con, "common/data")) { printf("content: %s\n", con.error); return 1; }
    pictures = getenv("DRY_PICTURES");
    test_climate();
    const int first = argc > 1 ? atoi(argv[1]) : 1, last = argc > 2 ? atoi(argv[2]) : argc > 1 ? first : SEEDS;
    atomic_int next = 0; job j = { &next, first, last }; pthread_t threads[WORKERS]; int started[WORKERS] = { 0 };
    for (int i = 1; i < WORKERS; i++) started[i] = !pthread_create(&threads[i], 0, worker, &j);
    worker(&j);
    for (int i = 1; i < WORKERS; i++) if (started[i]) pthread_join(threads[i], 0);
    for (int gen = 0; gen <= WORLD_GEN; gen++) {
        if (argc > 1) for (int seed = first; seed <= last; seed++) check_layout((u64)seed, gen);
        else { check_layout(1, gen); check_layout(7, gen); }
    }
    printf("test_dry: %d failures\n", atomic_load(&failures));
    return atomic_load(&failures) != 0;
}
