#include "phys/phys.h"
#include "sim/content.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { if (++failures < 60) { printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static content con;
static u32 mix(u32 h, const void *p, size_t n) { const u8 *b = p; while (n--) h = (h ^ *b++) * 16777619u; return h; }

/* ---- picture: ground, hill shade, water, and a dot for everything placed ---- */
static void dot(u8 *img, int n, float x, float z, float scale, float x0, float z0, int size, u32 rgb) {
    const int px = (int)((x - x0) * scale), pz = (int)((z - z0) * scale);
    for (int j = 0; j < size; j++) for (int i = 0; i < size; i++) if (px + i >= 0 && pz + j >= 0 && px + i < n && pz + j < n) {
        u8 *o = img + ((pz + j) * n + px + i) * 3; o[0] = (u8)(rgb >> 16); o[1] = (u8)(rgb >> 8); o[2] = (u8)rgb; }
}
static void picture(const char *file, const terrain *t, const world_layout *l, float cx, float cz, float span, int biomes) {
    static const float ground_rgb[GROUND_COUNT][3] = { { 205, 190, 140 }, { 190, 150, 105 }, { 120, 130, 70 }, { 85, 80, 50 }, { 125, 120, 115 }, { 240, 245, 250 }, { 80, 70, 50 }, { 60, 60, 66 } };
    static const float biome_rgb[BIOME_COUNT][3] = { { 90, 140, 200 }, { 220, 180, 100 }, { 90, 130, 60 }, { 230, 230, 240 }, { 120, 70, 130 }, { 200, 170, 90 } };
    enum { N = 1024 }; u8 *img = malloc(N * N * 3); const float scale = N / span, x0 = cx - span / 2, z0 = cz - span / 2; const vec3 light = v3_norm(v3(-1, 1.1f, -1));
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {
        const float wx = x0 + ((float)x + 0.5f) / scale, wz = z0 + ((float)y + 0.5f) / scale, h = terrain_height(t, wx, wz); float c[3] = { 0 };
        const u32 s = t->splat[clampi((int)((wz + WORLD_HALF) / 2 + 0.5f), 0, TERRAIN_N - 1) * TERRAIN_N + clampi((int)((wx + WORLD_HALF) / 2 + 0.5f), 0, TERRAIN_N - 1)];
        for (int k = 0; k < 3; k++) { if (biomes) c[k] = biome_rgb[terrain_biome(t, wx, wz)][k]; else for (int i = 0; i < GROUND_COUNT; i++) c[k] += (float)(s >> 4 * i & 15) / 15 * ground_rgb[i][k]; }
        const float shade = clampf(0.25f + 0.95f * v3_dot(terrain_normal(t, wx, wz), light), 0.1f, 1.3f), wet = h < 0 ? clampf(0.45f - h * 0.1f, 0, 0.92f) : 0;
        static const float water[3] = { 30, 75, 120 };
        for (int k = 0; k < 3; k++) img[(y * N + x) * 3 + k] = (u8)clampf(lerpf(c[k] * shade, water[k], wet), 0, 255);
    }
    if (l) {
        for (int i = 0; i < l->node_count; i++) { const node_def *d = con.nodes + l->nodes[i].type; dot(img, N, l->nodes[i].pos.x, l->nodes[i].pos.z, scale, x0, z0, span < 1000 ? 3 : 1, d->pickup ? 0xb0d060 : d->tool == TOOL_CHOP ? 0x204010 : d->tool == TOOL_MINE ? 0xd06020 : 0x90a0a0); }
        for (int i = 0; i < l->prop_count; i++) {
            const prop *p = l->props + i; const model_def *m = con.models + p->model;
            for (int b = 0; b < m->box_count; b++) { const box *q = con.boxes + m->box_first + b; const int k = (int)(maxf(q->half.x, q->half.z) * p->scale * scale * 1.5f) + 1;
                for (int v = -k; v <= k; v++) for (int u = -k; u <= k; u++) { const vec3 a = yaw_rotate(v3_mul(v3(q->center.x + q->half.x * (float)u / (float)k, 0, q->center.z + q->half.z * (float)v / (float)k), p->scale), p->yaw);
                    dot(img, N, p->pos.x + a.x, p->pos.z + a.z, scale, x0, z0, 1, q->half.y < 0.25f ? 0xc0b8a8 : 0x501818); } }
        }
        for (int i = 0; i < l->loot_count; i++) dot(img, N, l->loot[i].pos.x, l->loot[i].pos.z, scale, x0, z0, span < 1000 ? 5 : 2, 0xffe000);
    }
    FILE *f = fopen(file, "wb"); if (f) { fprintf(f, "P6 %d %d 255\n", N, N); fwrite(img, 3, N * N, f); fclose(f); }
    free(img);
}

/* ---- terrain ---- */
static void check_queries(const terrain *t) {
    rng r = rng_seed(5);
    for (int i = 0; i < 200000; i++) {
        const int x = (int)rng_below(&r, TERRAIN_N - 1), z = (int)rng_below(&r, TERRAIN_N - 1); const float fx = rng_f(&r), fz = rng_f(&r);
        const float *h = t->height + z * TERRAIN_N + x, wx = (float)x * 2 - WORLD_HALF, wz = (float)z * 2 - WORLD_HALF;
        CHECK(terrain_height(t, wx, wz) == h[0] && terrain_height(t, wx + 2, wz + 2) == h[TERRAIN_N + 1], "sample %d %d", x, z);
        /* Inside a triangle the height is the plane through its corners, and the normal is that plane's. */
        const float lo = minf(minf(h[0], h[1]), minf(h[TERRAIN_N], h[TERRAIN_N + 1])), hi = maxf(maxf(h[0], h[1]), maxf(h[TERRAIN_N], h[TERRAIN_N + 1])), at = terrain_height(t, wx + fx * 2, wz + fz * 2);
        const float expect = fx + fz <= 1 ? h[0] * (1 - fx - fz) + h[1] * fx + h[TERRAIN_N] * fz : h[TERRAIN_N + 1] * (fx + fz - 1) + h[TERRAIN_N] * (1 - fx) + h[1] * (1 - fz);
        CHECK(at >= lo - 1e-3f && at <= hi + 1e-3f && fabsf(at - expect) < 3e-3f * (1 + hi - lo), "cell %d %d: %f, expected %f", x, z, at, expect);
        if (fx > 0.05f && fx < 0.95f && fz > 0.05f && fabsf(fx + fz - 1) > 0.05f && fx + fz < 1.9f) {
            const vec3 n = terrain_normal(t, wx + fx * 2, wz + fz * 2); const float e = 0.02f, base = fx + fz <= 1 ? 1 : -1;
            const float dx = (terrain_height(t, wx + fx * 2 - e * base, wz + fz * 2) - at) / (-e * base);
            CHECK(fabsf(-n.x / n.y - dx) < 0.03f + fabsf(dx) * 0.02f, "normal at %d %d: %f, slope %f", x, z, -n.x / n.y, dx);
        }
    }
    CHECK(terrain_height(t, 9000, 9000) == t->height[TERRAIN_N * TERRAIN_N - 1] && terrain_height(t, -9000, 0) == terrain_height(t, -WORLD_HALF, 0), "not clamped");
    CHECK(isfinite(terrain_height(t, WORLD_HALF, WORLD_HALF)), "corner");
}

/* Where can one walk to from the start? Slopes under 42 degrees, wading up to 1.2 m. */
enum { WALK_N = 1025 };
static u8 *walkable_from_start(const terrain *t, const poi *start) {
    u8 *seen = calloc(WALK_N * WALK_N, 1); int *queue = malloc(sizeof(int) * WALK_N * WALK_N), n = 0;
#define AT(c) terrain_height(t, (float)((c) % WALK_N) * 4 - WORLD_HALF, (float)((c) / WALK_N) * 4 - WORLD_HALF)
    const int first = (int)((start->pos.z + WORLD_HALF) / 4 + 0.5f) * WALK_N + (int)((start->pos.x + WORLD_HALF) / 4 + 0.5f);
    seen[first] = 1; queue[n++] = first;
    for (int i = 0; i < n; i++) {
        const int c = queue[i], x = c % WALK_N, z = c / WALK_N; const float h = AT(c);
        static const int step[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            const int nx = x + step[k][0], nz = z + step[k][1], o = nz * WALK_N + nx;
            if (nx < 0 || nz < 0 || nx >= WALK_N || nz >= WALK_N || seen[o]) continue;
            const float to = AT(o), mid = terrain_height(t, (float)(x + nx) * 2 - WORLD_HALF, (float)(z + nz) * 2 - WORLD_HALF);
            if (to < -1.2f || fabsf(mid - h) > 1.8f || fabsf(to - mid) > 1.8f) continue;
            seen[o] = 1; queue[n++] = o;
        }
    }
    free(queue); return seen;
}

/* The trees of the woods stand behind everything older in the list, which is what it was before they were trees: a
 * world somebody plays in keeps every node it had, with its number. They are what the decoration of their kind and
 * size was, no two in one place, none on a road, and the list has room to spare. */
static void check_woods(const terrain *t, const world_layout *l, u64 seed) {
    static const struct { u64 seed; int count; u32 types, places, turns; } was[] = { { 1, 30300, 0x9ce9cf11, 0x76c41f67, 0x12749463 }, { 2, 31244, 0x6f794070, 0x48ecf6de, 0x48dccfd7 },
                                                                               { 7, 29220, 0x3a43f84f, 0xef8d2015, 0xa3922069 } };
    const int old = l->node_count - l->wood_count - l->cave_nodes;
    u64 types = 7, places = 7, turns = 7;
    for (int i = 0; i < old; i++) { const node_spawn *n = l->nodes + i; types = hash_bytes(&n->type, 2, types); places = hash_bytes(&n->pos, 12, places); turns = hash_bytes(&n->yaw, 8, turns); }
    for (size_t k = 0; k < COUNT(was); k++) if (was[k].seed == seed)
        CHECK(old == was[k].count && (u32)types == was[k].types && (u32)places == was[k].places && (u32)turns == was[k].turns, "seed %llu: the %d older nodes are not the ones they were: %08x %08x %08x",
              (unsigned long long)seed, old, (u32)types, (u32)places, (u32)turns);
    printf("  %d trees of the woods behind %d older nodes: %d of %d places taken\n", l->wood_count, old, l->node_count, MAX_NODES);
    CHECK(l->wood_count > 20000 && l->node_count < MAX_NODES * 4 / 5 && old < OLD_NODES, "%d trees of the woods, %d nodes", l->wood_count, l->node_count);
    int kind_of[MAX_NODE_DEFS], per_kind[DECOR_COUNT] = { 0 };
    for (int i = 0; i < MAX_NODE_DEFS; i++) kind_of[i] = -1;
    for (int k = 0; k < DECOR_COUNT; k++) if (decor_trees[k].node) {
        const int type = content_find_node(&con, decor_trees[k].node);
        CHECK(type >= 0 && con.nodes[type].tool == TOOL_CHOP && !con.nodes[type].pickup && con.nodes[type].stump_model < con.model_count && con.models[con.nodes[type].model].box_count
              && !strcmp(con.models[con.nodes[type].model].id, decor_models[k]), "%s is no tree to fell that looks like %s", decor_trees[k].node, decor_models[k]);
        if (type >= 0) kind_of[type] = k;
    }
    enum { SIDE = 512 };
    int *first = malloc(sizeof(int) * SIDE * SIDE), *next = malloc(sizeof(int) * MAX_NODES), close = 0, rubble = 0, small = 0;
    for (int i = 0; i < SIDE * SIDE; i++) first[i] = -1;
    #define SQUARE(p, dx, dz) (clampi((int)(((p).z + WORLD_HALF) / 8) + (dz), 0, SIDE - 1) * SIDE + clampi((int)(((p).x + WORLD_HALF) / 8) + (dx), 0, SIDE - 1))
    for (int i = 0; i < l->node_count; i++) { const int c = SQUARE(l->nodes[i].pos, 0, 0); next[i] = first[c]; first[c] = i; }
    for (int i = old; i < l->node_count; i++) {
        const node_spawn *n = l->nodes + i; const int k = kind_of[n->type];
        if (k < 0) { CHECK(0, "%s among the trees of the woods", con.nodes[n->type].id); continue; }
        per_kind[k]++; small += n->scale < decor_trees[k].least;
        rubble += t->splat[(int)((n->pos.z + WORLD_HALF) / TERRAIN_STEP + 0.5f) * TERRAIN_N + (int)((n->pos.x + WORLD_HALF) / TERRAIN_STEP + 0.5f)] >> 28 > 2;
        for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) for (int o = first[SQUARE(n->pos, dx, dz)]; o >= 0; o = next[o])
            close += o != i && hypotf(l->nodes[o].pos.x - n->pos.x, l->nodes[o].pos.z - n->pos.z) < 0.9f;
        CHECK(hypotf(n->pos.x - l->pois[0].pos.x, n->pos.z - l->pois[0].pos.z) > 3, "a tree where one arrives");
    }
    #undef SQUARE
    CHECK(!close && !rubble && !small, "trees of the woods: %d within 0.9 m of another node, %d on roads and yards, %d smaller than a tree", close, rubble, small);
    for (int k = 0; k < DECOR_COUNT; k++) if (decor_trees[k].node) { printf("  %-16s %d\n", decor_trees[k].node, per_kind[k]); CHECK(per_kind[k] > 100, "%d of %s", per_kind[k], decor_trees[k].node); }
    free(first); free(next);
    /* What is left to look at is undergrowth: nothing of a tree's size */
    static decor list[384];
    int left = 0, trees = 0;
    for (float z = -WORLD_HALF; z < WORLD_HALF; z += DECOR_CELL) for (float x = -WORLD_HALF; x < WORLD_HALF; x += DECOR_CELL) {
        const int n = world_decor(t, x, z, DECOR_CELL, DECOR_TALL, list, 384);
        for (int i = 0; i < n; i++) left += decor_trees[list[i].kind].node && list[i].scale >= decor_trees[list[i].kind].least;
        trees += world_decor(t, x, z, DECOR_CELL, DECOR_TREES, list, 384);
    }
    CHECK(!left && trees >= l->wood_count && trees < l->wood_count * 5 / 4, "%d trees are left to look at; %d grew, %d stand", left, trees, l->wood_count);
}

static u32 check_world(u64 seed, int pictures) {
    terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l);
    const double a = now(); terrain_generate(t, seed, MAP_REGION, 0); const double b = now(); world_populate(l, t, &con); const double c = now();
    printf("seed %llu: generate %.0f ms, populate %.0f ms, %d pois, %d props, %d loot, %d nodes\n", (unsigned long long)seed, b - a, c - b, l->poi_count, l->prop_count, l->loot_count, l->node_count);

    long count[BIOME_COUNT] = { 0 }; float top = -1e9f, bottom = 1e9f; long wet = 0, flat_city = 0, city = 0;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) {
        const u32 s = t->splat[i]; int sum = 0; for (int k = 0; k < 8; k++) sum += (int)(s >> 4 * k & 15);
        if (sum != 15 || t->biome[i] >= BIOME_COUNT || !isfinite(t->height[i])) { CHECK(0, "sample %d: weights %d, biome %d", i, sum, t->biome[i]); break; }
        count[t->biome[i]]++; top = maxf(top, t->height[i]); bottom = minf(bottom, t->height[i]);
        if (t->biome[i] == BIOME_COAST && t->height[i] > -5) { city++; wet += t->height[i] < 0; flat_city += fabsf(t->height[i]) < 4; }
    }
    /* The five lands of the region; the savanna is another map's (test_dry) */
    for (int k = 0; k < BIOME_SAVANNA; k++) CHECK(count[k] > TERRAIN_N * TERRAIN_N / 25, "%s covers only %ld samples", biome_names[k], count[k]);
    CHECK(!count[BIOME_SAVANNA], "%ld samples of savanna in the region", count[BIOME_SAVANNA]);
    CHECK(top > 280 && top < 460 && bottom > -30, "heights %f..%f", bottom, top);
    CHECK(flat_city > city * 13 / 20 && wet > city / 5, "city: %ld flat, %ld wet of %ld", flat_city, wet, city);
    CHECK(terrain_biome(t, -1500, 0) == BIOME_DESERT && terrain_biome(t, 0, -1800) == BIOME_HIGHLAND && terrain_biome(t, 1500, 1500) == BIOME_MARSH && terrain_biome(t, -200, 1650) == BIOME_COAST, "biomes in the wrong place");
    check_queries(t);

    poi again[MAX_POIS]; const int n = terrain_pois(t, again);
    CHECK(n == l->poi_count && !memcmp(again, l->pois, sizeof(poi) * (size_t)n), "terrain_pois and world_populate disagree");
    CHECK(n >= 25 && n <= 35 && l->pois[0].kind == POI_START && l->pois[1].kind == POI_CLIMATE_STATION && l->pois[1].biome == BIOME_HIGHLAND, "%d pois", n);
    /* The first tools and a fire lie around the start, whatever the seed: a hatchet, a pickaxe and a campfire take 10 sticks, 10 stones, 8 fibre */
    static const char *const first[] = { "stick", "stone", "fiber", "flint" };
    static const int enough[] = { 12, 12, 12, 3 };
    for (int k = 0; k < 4; k++) {
        const int item = content_find_item(&con, first[k]); int lies = 0; float nearest = 1e9f;
        for (int i = 0; i < l->node_count; i++) {
            const node_def *d = con.nodes + l->nodes[i].type; const float off = hypotf(l->nodes[i].pos.x - l->pois[0].pos.x, l->nodes[i].pos.z - l->pois[0].pos.z);
            if (!d->pickup || off > 40) continue;
            for (int q = 0; q < 3; q++) if (d->finish[q].count && d->finish[q].item == item) { lies += d->finish[q].count; nearest = minf(nearest, off); }
        }
        CHECK(lies >= enough[k] && nearest < 16, "start: %d %s within 40 m, the nearest at %.0f m", lies, first[k], nearest);
    }
    int kinds = 0, biomes = 0;
    u8 *seen = walkable_from_start(t, l->pois);
    for (int i = 0; i < n; i++) {
        const poi *p = l->pois + i; kinds |= 1 << p->kind; biomes |= 1 << p->biome;
        const int at = (int)((p->pos.z + WORLD_HALF) / 4 + 0.5f) * WALK_N + (int)((p->pos.x + WORLD_HALF) / 4 + 0.5f);
        CHECK(seen[at], "%s at %.0f %.0f can't be reached", poi_names[p->kind], p->pos.x, p->pos.z);
        for (int k = 0; k < 32; k++) {
            const float an = (float)k * 0.196f, r = p->radius * 0.8f * (float)(k % 4 + 1) / 4, h = terrain_height(t, p->pos.x + r * cosf(an), p->pos.z + r * sinf(an));
            CHECK(fabsf(h - p->pos.y) < 0.6f, "%s at %.0f %.0f not flat: %f", poi_names[p->kind], p->pos.x, p->pos.z, h - p->pos.y);
        }
        for (int k = 0; k < i; k++) CHECK(v3_dist(p->pos, l->pois[k].pos) > p->radius + l->pois[k].radius + 5, "%s and %s overlap", poi_names[p->kind], poi_names[l->pois[k].kind]);
        int props = 0, loot = 0;
        for (int k = 0; k < l->prop_count; k++) props += l->props[k].poi == i;
        for (int k = 0; k < l->loot_count; k++) loot += l->loot[k].poi == i;
        static const char *const heart[POI_KIND_COUNT] = { [POI_CLIMATE_STATION] = "climate_station_hall", [POI_GAS_STATION] = "shop_ruin", [POI_BUNKER] = "bunker_shell", [POI_FACTORY] = "factory_hall", [POI_RADIO_TOWER] = "radio_tower", [POI_HOSPITAL] = "hospital_block", [POI_CRASH_SITE] = "helicopter_wreck", [POI_CAMP] = "tent" };
        int main_one = !heart[p->kind]; for (int k = 0; k < l->prop_count && !main_one; k++) main_one = l->props[k].poi == i && !strcmp(con.models[l->props[k].model].id, heart[p->kind]);
        CHECK(main_one, "%s at %.0f %.0f has no %s", poi_names[p->kind], p->pos.x, p->pos.z, heart[p->kind]);
        CHECK(props >= 8 && loot >= 3, "%s at %.0f %.0f: %d props, %d loot", poi_names[p->kind], p->pos.x, p->pos.z, props, loot);
        if (pictures) printf("  %-16s %-15s %6.0f %6.0f  h %6.1f  %3d props %2d loot\n", poi_names[p->kind], biome_names[p->biome], p->pos.x, p->pos.z, p->pos.y, props, loot);
    }
    CHECK(kinds == (1 << POI_KIND_COUNT) - 1 && biomes == (1 << BIOME_SAVANNA) - 1, "kinds %x biomes %x", kinds, biomes);
    /* Nobody walks off the map: every reachable edge cell would be a hole in the rim. */
    for (int i = 0; i < WALK_N; i++) CHECK(!seen[i] && !seen[i * WALK_N] && !seen[(WALK_N - 1) * WALK_N + i] && !seen[i * WALK_N + WALK_N - 1], "the edge can be reached at %d: %d %d %d %d", i, seen[i], seen[i * WALK_N], seen[(WALK_N - 1) * WALK_N + i], seen[i * WALK_N + WALK_N - 1]);
    int water = 0; for (float x = -150; x <= 150; x += 4) for (float z = -150; z <= 150; z += 4) water |= terrain_height(t, l->pois[0].pos.x + x, l->pois[0].pos.z + z) < -0.6f;
    CHECK(water && terrain_biome(t, l->pois[0].pos.x, l->pois[0].pos.z) == BIOME_FOREST, "the start is not in the forest near water");
    free(seen);

    /* Everything together in the physics: loot lies free and on a floor, nodes grow outside of buildings. */
    phys *p = phys_create(t);
    int lying = 0, leaning = 0, step_count = 0;
    for (int i = 0; i < l->prop_count; i++) {
        const prop *q = l->props + i; const model_def *m = con.models + q->model;
        CHECK(q->model < con.model_count && fabsf(q->pos.x) < WORLD_HALF && fabsf(q->pos.z) < WORLD_HALF && q->scale > 0, "prop %d", i);
        /* What lies on a slope lies on it with all four corners, and its physics follows in steps */
        static box steps[1 << 17];
        const int cut = prop_boxes(q, con.boxes + m->box_first, m->box_count, steps + step_count, (int)COUNT(steps) - step_count);
        CHECK(phys_add(p, BODY_PROP, (u32)i, q->pos, q->yaw, q->scale, cut ? steps + step_count : con.boxes + m->box_first, cut ? cut : m->box_count) != PHYS_NONE, "physics full");
        step_count += cut;
        CHECK(fabsf(v3_len(q->up) - 1) < 1e-3f && q->up.y > 0.9f && (m->lies || q->up.y == 1 || !strcmp(m->id, "boulder") || !strncmp(m->id, "outcrop", 7)), "%s leans by %f %f %f", m->id, q->up.x, q->up.y, q->up.z);
        if (m->lies) {
            float hx = 0, hz = 0, top = 0; lying++;
            for (int k = 0; k < m->box_count; k++) { const box *o = con.boxes + m->box_first + k; hx = maxf(hx, fabsf(o->center.x) + o->half.x); hz = maxf(hz, fabsf(o->center.z) + o->half.z); top = maxf(top, o->center.y + o->half.y); }
            for (int k = 0; k < 4; k++) {
                const vec3 c = v3_add(q->pos, quat_rotate(prop_turn(q), v3(k & 1 ? hx * 0.9f : -hx * 0.9f, 0, k & 2 ? hz * 0.9f : -hz * 0.9f)));
                CHECK(c.y - terrain_height(t, c.x, c.z) < 0.15f, "a corner of %s at %.0f %.0f hangs %.2f m in the air", m->id, q->pos.x, q->pos.z, c.y - terrain_height(t, c.x, c.z));
            }
            if (m->box_count == 1 && cut) for (int k = -1; k <= 1; k += 2) {       /* the roof at both ends is where it is seen */
                const vec3 roof = v3_add(q->pos, quat_rotate(prop_turn(q), hx > hz ? v3((float)k * hx * 0.8f, top, 0) : v3(0, top, (float)k * hz * 0.8f)));
                ray_hit h; leaning++;
                CHECK(phys_raycast(p, v3_add(roof, v3(0, 3, 0)), v3(0, -1, 0), 8, BODY_BIT(BODY_PROP), PHYS_NONE, &h) && h.owner == (u32)i && fabsf(h.pos.y - roof.y) < 0.3f,
                      "the roof of %s at %.0f %.0f is not where it shows", m->id, q->pos.x, q->pos.z);
            }
        }
        CHECK(fabsf(q->pos.y - terrain_height(t, q->pos.x, q->pos.z)) < 4.5f, "%s floats by %f", m->id, q->pos.y - terrain_height(t, q->pos.x, q->pos.z));
    }
    printf("  %d things lie on the ground, the roofs of %d leaning ones were looked for; %d boxes in steps\n", lying, leaning / 2, step_count);
    CHECK(lying > 300 && leaning > 100, "nothing lies on a slope");
    for (int i = 0; i < l->loot_count; i++) {
        const loot_spawn *s = l->loot + i; const model_def *m = con.models + con.loot[s->table].model; u32 hit;
        CHECK(s->table < con.loot_count, "loot %d", i);
        if (phys_overlap(p, v3_add(s->pos, v3(0, 0.02f, 0)), s->yaw, con.boxes + m->box_first, m->box_count, BODY_SOLID, 0.03f, &hit, 1)) CHECK(0, "loot %s of %s inside %s", m->id, s->poi < n ? poi_names[l->pois[s->poi].kind] : "a road", con.models[l->props[phys_get(p, hit)->owner].model].id);
        ray_hit h; CHECK(phys_raycast(p, v3_add(s->pos, v3(0, 0.3f, 0)), v3(0, -1, 0), 2, BODY_SOLID, PHYS_NONE, &h) && fabsf(h.pos.y - s->pos.y) < 0.12f, "loot %s of %s hangs %f above the floor", m->id, s->poi < n ? poi_names[l->pois[s->poi].kind] : "a road", s->pos.y - h.pos.y);
    }
    int per_kind[MAX_NODE_DEFS] = { 0 };
    for (int i = 0; i < l->node_count; i++) {
        const node_spawn *s = l->nodes + i; const node_def *d = con.nodes + s->type; per_kind[s->type]++;
        CHECK(s->type < con.node_count && s->pos.y >= minf(d->min_height, 0) - 1.5f && s->pos.y <= d->max_height, "node %s at height %f", d->id, s->pos.y);
        if (d->min_height >= 0) CHECK(terrain_height(t, s->pos.x, s->pos.z) > 0, "%s in the water", d->id);
        CHECK(d->grounds >> terrain_ground(t, s->pos.x, s->pos.z) & 1, "%s on %d", d->id, terrain_ground(t, s->pos.x, s->pos.z));
        u32 hit; if (phys_sphere(p, v3_add(s->pos, v3(0, 0.6f, 0)), 0.3f, BODY_SOLID, &hit, 1)) CHECK(0, "%s inside %s", d->id, con.models[l->props[phys_get(p, hit)->owner].model].id);
    }
    if (pictures) for (int i = 0; i < con.node_count; i++) printf("  %-18s %d\n", con.nodes[i].id, per_kind[i]);
    check_woods(t, l, seed);
    /* A walker gets out of the start, and through the door of every house. */
    int doors = 0, open = 0;
    for (int i = 0; i < l->prop_count; i++) {
        const prop *q = l->props + i; const char *id = con.models[q->model].id; float depth;
        if (!strcmp(id, "house_ruin")) depth = 3.5f; else if (!strcmp(id, "shop_ruin")) depth = 4; else if (!strcmp(id, "bunker_shell")) depth = 5; else if (!strcmp(id, "factory_hall")) depth = 7; else if (!strcmp(id, "hospital_block")) depth = 6; else if (!strcmp(id, "climate_station_hall")) depth = 9; else continue;
        capsule_state s = { .pos = v3_add(q->pos, yaw_rotate(v3(0, 0.05f, depth + 1), q->yaw)) }; s.pos.y = maxf(s.pos.y, terrain_height(t, s.pos.x, s.pos.z));
        const vec3 go = yaw_rotate(v3(0, 0, -3), q->yaw);
        for (int k = 0; k < 70; k++) { s.vel = v3(go.x, s.vel.y - 0.3f, go.z); phys_capsule_move(p, &s, 0.35f, 1.8f, 0.35f, 1 / 60.f, BODY_SOLID, PHYS_NONE); }
        doors++; open += yaw_rotate(v3_sub(s.pos, q->pos), -q->yaw).z < depth - 0.8f;
    }
    printf("  %d of %d doors are open to walk in\n", open, doors);
    CHECK(doors > 30 && open >= doors * 95 / 100, "blocked doors");
    phys_destroy(p);

    if (pictures) {
        char name[64];
        snprintf(name, sizeof name, "build/world_%llu.ppm", (unsigned long long)seed); picture(name, t, l, 0, 0, 4096, 0);
        snprintf(name, sizeof name, "build/world_%llu_biomes.ppm", (unsigned long long)seed); picture(name, t, 0, 0, 0, 4096, 1);
        int done = 0;
        for (int i = 0; i < n; i++) if (!(done >> l->pois[i].kind & 1)) { done |= 1 << l->pois[i].kind; snprintf(name, sizeof name, "build/world_%llu_poi%d.ppm", (unsigned long long)seed, l->pois[i].kind); picture(name, t, l, l->pois[i].pos.x, l->pois[i].pos.z, 200, 0); }
    }
    u32 h = mix(2166136261u, t->height, sizeof t->height); h = mix(h, t->splat, sizeof t->splat);
    h = mix(h, l->props, sizeof l->props); h = mix(h, l->loot, sizeof l->loot); h = mix(h, l->nodes, sizeof l->nodes);
    free(t); free(l);
    return h;
}

/* Field by field: node_spawn and poi have padding */
static u32 layout_hash(const world_layout *l) {
    u32 h = 2166136261u;
    h = mix(h, &l->poi_count, 4); h = mix(h, &l->prop_count, 4); h = mix(h, &l->loot_count, 4); h = mix(h, &l->node_count, 4); h = mix(h, &l->wood_count, 4);
    for (int i = 0; i < l->poi_count; i++) { const poi *p = l->pois + i; h = mix(h, &p->kind, 1); h = mix(h, &p->biome, 1); h = mix(h, &p->radius, 4); h = mix(h, &p->pos, 12); h = mix(h, &p->yaw, 4); }
    for (int i = 0; i < l->prop_count; i++) { const prop *p = l->props + i; h = mix(h, &p->model, 2); h = mix(h, &p->poi, 2); h = mix(h, &p->pos, 12); h = mix(h, &p->yaw, 4); h = mix(h, &p->scale, 4); h = mix(h, &p->up, 12); }
    for (int i = 0; i < l->loot_count; i++) { const loot_spawn *p = l->loot + i; h = mix(h, &p->table, 2); h = mix(h, &p->poi, 2); h = mix(h, &p->pos, 12); h = mix(h, &p->yaw, 4); }
    for (int i = 0; i < l->node_count; i++) { const node_spawn *p = l->nodes + i; h = mix(h, &p->type, 2); h = mix(h, &p->pos, 12); h = mix(h, &p->yaw, 4); h = mix(h, &p->scale, 4); }
    return h;
}
/* The places without what follows from the ground, height and lean: saves know their nodes and stations by these. Whoever
 * changes how things sit on slopes must not change them */
static u32 places_hash(const world_layout *l) {
    u32 h = 2166136261u;
    h = mix(h, &l->prop_count, 4); h = mix(h, &l->node_count, 4); h = mix(h, &l->wood_count, 4);
    for (int i = 0; i < l->prop_count; i++) { const prop *p = l->props + i; h = mix(h, &p->model, 2); h = mix(h, &p->poi, 2); h = mix(h, &p->pos.x, 4); h = mix(h, &p->pos.z, 4); h = mix(h, &p->yaw, 4); h = mix(h, &p->scale, 4); }
    for (int i = 0; i < l->node_count; i++) { const node_spawn *p = l->nodes + i; h = mix(h, &p->type, 2); h = mix(h, &p->pos.x, 4); h = mix(h, &p->pos.z, 4); h = mix(h, &p->yaw, 4); h = mix(h, &p->scale, 4); }
    return h;
}
static void test_places(void) {
    static const struct { u64 seed; int map; u32 places; } was[] = { { 1, MAP_REGION, 0xc54f66cc }, { 3, MAP_REGION, 0x6bdeafc1 }, { 7, MAP_REGION, 0x5533be6b }, { 1, MAP_DRY, 0x0e56caa8 }, { 3, MAP_DRY, 0x26b3543f }, { 7, MAP_DRY, 0x3d6dadf0 } };
    terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l);
    for (size_t i = 0; i < COUNT(was); i++) {
        terrain_generate(t, was[i].seed, was[i].map, 0); world_populate(l, t, &con);
        const u32 places = places_hash(l);
        CHECK(places == was[i].places, "seed %llu of map %d: things are not where they were: %08x", (unsigned long long)was[i].seed, was[i].map, places);
    }
    free(t); free(l);
}
/* Rows in any order and split give the same terrain. And the region of seed 3 is what it was before there were other
 * maps and a sixth biome: a world somebody plays in is made again from its seed on every start, so whoever changes
 * these numbers moves the ground under every base there is. */
static void test_rows(void) {
    terrain *a = calloc(1, sizeof *a), *b = calloc(1, sizeof *b); world_layout *l = calloc(1, sizeof *l);
    terrain_generate(a, 3, MAP_REGION, 0);
    for (int part = 7; part >= 0; part--) terrain_rows(b, 3, MAP_REGION, 0, part * TERRAIN_N / 8, (part + 1) * TERRAIN_N / 8);
    terrain_finish(b);
    CHECK(!memcmp(a, b, sizeof *a), "rows in parts differ");
    world_populate(l, a, &con);
    const u32 height = mix(2166136261u, a->height, sizeof a->height), splat = mix(2166136261u, a->splat, sizeof a->splat), biomes = mix(2166136261u, a->biome, sizeof a->biome), layout = layout_hash(l);
    CHECK(height == 0x1934ed4a && splat == 0x21652c19 && biomes == 0x10c2b8cf && layout == 0xd4a47a8d && a->map == MAP_REGION,
          "the old map of seed 3 is not what it was: height %08x splat %08x biome %08x layout %08x", height, splat, biomes, layout);
    /* So is the first Dry Basin, and the second one is another country */
    terrain_generate(a, 3, MAP_DRY, 0); terrain_generate(b, 3, MAP_DRY, 1);
    const u32 dry = mix(2166136261u, a->height, sizeof a->height), dry_splat = mix(2166136261u, a->splat, sizeof a->splat);
    CHECK(dry == 0x0fc29fc4 && dry_splat == 0x955c1acf, "the old Dry Basin of seed 3 is not what it was: height %08x splat %08x", dry, dry_splat);
    CHECK(memcmp(a->height, b->height, sizeof a->height), "gen 1 has the hills of gen 0");
    free(a); free(b); free(l);
}
/* The worlds of this version, with more hills and with caves: since 0.5 people play in them, so their ground, what
 * stands on it and where the caves lie stay as they are too. And the old ones have no caves. */
static void test_new_worlds(void) {
    static const struct { int map; u32 height, splat, biomes, layout, caves; int count; } was[] = {
        { MAP_REGION, 0x782bb018, 0x72174c79, 0x10c2b8cf, 0x8ec148ba, 0xd1c92e79, 14 },
        { MAP_DRY, 0x030b1ec1, 0x5d506c12, 0x09db4540, 0x7b8083a0, 0x7d878308, 14 },
    };
    terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l);
    for (size_t i = 0; i < COUNT(was); i++) {
        terrain_generate(t, 3, was[i].map, 0); world_populate(l, t, &con);
        CHECK(t->gen == 0 && !t->cave_count && !l->cave_nodes, "an old world of map %d has %d caves", was[i].map, t->cave_count);
        terrain_generate(t, 3, was[i].map, 1); world_populate(l, t, &con);
        const u32 height = mix(2166136261u, t->height, sizeof t->height), splat = mix(2166136261u, t->splat, sizeof t->splat), biomes = mix(2166136261u, t->biome, sizeof t->biome), layout = layout_hash(l);
        u32 caves = 2166136261u;
        for (int k = 0; k < t->cave_count; k++) { const cave *c = &t->caves[k]; caves = mix(caves, &c->shape, 1); caves = mix(caves, &c->lair, 1); caves = mix(caves, &c->pos, 12); caves = mix(caves, &c->yaw, 4); }
        CHECK(t->gen == 1 && height == was[i].height && splat == was[i].splat && biomes == was[i].biomes && layout == was[i].layout && caves == was[i].caves && t->cave_count == was[i].count,
              "gen 1 of seed 3, map %d, is not what it was: { 0x%08x, 0x%08x, 0x%08x, 0x%08x, 0x%08x, %d }", was[i].map, height, splat, biomes, layout, caves, t->cave_count);
    }
    free(t); free(l);
}
static void test_empty_content(void) {
    static content none; terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l);
    terrain_generate(t, 3, MAP_REGION, 0); world_populate(l, t, &none);
    CHECK(l->poi_count > 25 && !l->prop_count && !l->node_count && !l->loot_count, "empty content");
    free(t); free(l);
}

static void test_weather(void) {
    CHECK(fabsf(day_fraction(0) - 0.33f) < 1e-6f && day_index(0) == 0 && day_index(DAY_SECONDS) == 1 && day_index(DAY_SECONDS * 0.68) == 1, "clock");
    for (double s = 0; s < DAY_SECONDS * 2; s += 7) {
        const vec3 d = sun_direction(s); const float f = day_fraction(s);
        CHECK(f >= 0 && f < 1 && fabsf(v3_len(d) - 1) < 1e-4f && (d.y > 0) == (sun_height(s) > 0) , "sun at %f", f);
    }
    CHECK(fabsf(sun_height((0.5 - 0.33) * DAY_SECONDS) - 1) < 1e-4f, "noon");
    const double noonish = (0.6 - 0.33) * DAY_SECONDS, night = (1.1 - 0.33) * DAY_SECONDS, year = 4.0 * DAY_SECONDS * SEASON_DAYS, quarter = year / 4;
    const weather clear = { .cloud = 0.12f, .intensity = 1 };
    const struct { biome b; double time; float altitude, low, high; } want[] = {
        { BIOME_FOREST, noonish, 25, 13, 15 }, { BIOME_FOREST, night, 25, 1, 3 }, { BIOME_DESERT, quarter + noonish, 30, 42, 48 }, { BIOME_HIGHLAND, 3 * quarter + night, 170, -31, -28 }, { BIOME_DESERT, quarter + night, 30, 12, 20 },
    };
    for (size_t i = 0; i < COUNT(want); i++) { const float v = air_temperature(&clear, want[i].b, want[i].time, want[i].altitude); CHECK(v >= want[i].low && v <= want[i].high, "temperature %zu: %f", i, v); }
    weather hot = clear; hot.kind = WEATHER_HEAT_WAVE; CHECK(air_temperature(&hot, BIOME_DESERT, quarter + noonish, 30) <= 48.5f && air_temperature(&hot, BIOME_FOREST, quarter + noonish, 30) > air_temperature(&clear, BIOME_FOREST, quarter + noonish, 30) + 3, "heat wave");
    CHECK(biome_toxicity(&clear, BIOME_MARSH, 1) > 0.2f && biome_toxicity(&clear, BIOME_FOREST, 20) == 0 && biome_radiation(BIOME_MARSH) > biome_radiation(BIOME_FOREST), "toxicity");

    for (u64 seed = 1; seed <= 12; seed++) {
        rng r = rng_seed(seed); weather w; weather_init(&w, &r); long ticks[SEASON_COUNT][WEATHER_KIND_COUNT] = { 0 }; float top = 0;
        weather last = w; const float dt = 0.1f; int seen_next = 1;
        for (double s = 0; s < year; s += dt) {
            weather_tick(&w, &r, s, dt); if (day_index(s) % SEASON_DAYS) ticks[w.season][w.kind]++;   /* the last weather may run into a new season */ top = maxf(top, w.flood);
            CHECK(w.season == (int)(day_index(s) / SEASON_DAYS % SEASON_COUNT), "season %d", w.season);
            CHECK(w.intensity >= 0 && w.intensity <= 1 && w.cloud >= 0 && w.cloud <= 1 && w.rain >= 0 && w.rain <= 1 && w.wind >= 0 && w.wind < 40 && w.flood >= 0 && w.flood <= 2, "range");
            CHECK(fabsf(w.rain - last.rain) < 0.02f && fabsf(w.cloud - last.cloud) < 0.02f && fabsf(w.flood - last.flood) < 0.005f && fabsf(w.intensity - last.intensity) < 0.01f + (w.kind != last.kind), "jump in %s", weather_names[w.kind]);
            if (w.kind != last.kind) seen_next &= w.kind == last.next;
            const float air = air_temperature(&w, BIOME_FOREST, s, 25), before = air_temperature(&last, BIOME_FOREST, s - dt, 25); CHECK(fabsf(air - before) < 0.4f || s < 1, "temperature jumps %f", air - before);
            last = w;
        }
        CHECK(seen_next, "the forecast was wrong");
        CHECK(!ticks[SEASON_SCORCH][WEATHER_BLIZZARD] && !ticks[SEASON_FROST][WEATHER_HEAT_WAVE] && !ticks[SEASON_FROST][WEATHER_RAIN], "weather out of season");
        CHECK(ticks[SEASON_FROST][WEATHER_BLIZZARD] && ticks[SEASON_SCORCH][WEATHER_HEAT_WAVE] && ticks[SEASON_STORM][WEATHER_RAIN], "seed %llu: a season without its weather", (unsigned long long)seed);
        if (seed == 1) for (int k = 0; k < SEASON_COUNT; k++) { printf("  %-7s", season_names[k]); for (int i = 0; i < WEATHER_KIND_COUNT; i++) printf(" %s %.0f%%", weather_names[i], (double)ticks[k][i] * 100 * dt / quarter * 1.2); printf("\n"); }
        weather_force(&w, WEATHER_FLOOD, 500); for (int i = 0; i < 3000; i++) weather_tick(&w, &r, 100, dt);
        CHECK(w.kind == WEATHER_FLOOD && w.intensity == 1 && w.flood > 1.5f, "forced flood %f", w.flood);
        weather_force(&w, WEATHER_CLEAR, 1e6f); for (int i = 0; i < 6000; i++) weather_tick(&w, &r, 100, dt);
        CHECK(w.kind == WEATHER_CLEAR && w.flood < 0.05f && w.rain == 0, "after the flood %f", w.flood);
        weather_tick(&w, &r, 100, 2e6f); CHECK(w.remaining > 0, "long tick");
    }
}

/* Decoration: the same on every visit, on dry land, off roads and yards */
static void test_decor(void) {
    static terrain t; static decor a[384], b[384];
    terrain_generate(&t, 1, MAP_REGION, 0);
    int total = 0;
    for (int near = 0; near < 2; near++) for (float z = -WORLD_HALF; z < WORLD_HALF; z += 64) for (float x = -WORLD_HALF; x < WORLD_HALF; x += 64) {
        const int n = world_decor(&t, x, z, 64, near, a, 384), m = world_decor(&t, x, z, 64, near, b, 384);
        CHECK(n == m && !memcmp(a, b, (size_t)n * sizeof *a), "cell %g %g changes", (double)x, (double)z);
        CHECK(n < 384, "cell %g %g is full", (double)x, (double)z);
        for (int i = 0; i < n; i++) {
            const int cx = (int)((a[i].pos.x + WORLD_HALF) / TERRAIN_STEP + 0.5f), cz = (int)((a[i].pos.z + WORLD_HALF) / TERRAIN_STEP + 0.5f);
            CHECK(a[i].kind < DECOR_COUNT && a[i].scale > 0 && terrain_height(&t, a[i].pos.x, a[i].pos.z) > 0.3f, "decoration %d", a[i].kind);
            CHECK(t.splat[cz * TERRAIN_N + cx] >> 28 <= 2, "decoration on rubble");
        }
        total += n;
    }
    for (int i = 0; i < DECOR_COUNT; i++) CHECK(content_find_model(&con, decor_models[i]) >= 0, "no model %s", decor_models[i]);
    CHECK(total > 10000, "only %d decorations", total);
    printf("%d decorations\n", total);
}

int main(int argc, char **argv) {
    if (content_load(&con, "common/data")) { printf("content: %s\n", con.error); return 1; }
    test_weather();
    if (argc > 1) check_world(strtoull(argv[1], 0, 0), 1);
    else {
        const u32 a = check_world(1, 1), b = check_world(1, 0), c = check_world(2, 0);
        CHECK(a == b, "not deterministic"); CHECK(a != c, "seeds do not matter");
        test_decor(); test_places(); test_rows(); test_new_worlds(); test_empty_content();
    }
    printf("test_world: %d failures\n", failures);
    return failures != 0;
}
