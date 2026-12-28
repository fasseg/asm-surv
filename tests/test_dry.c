/* The dry basin (MAP_DRY): what every seed has to give so that a game can start there. */
#include "sim/content.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static atomic_int failures;
#define CHECK(c, ...) do { if (!(c)) { if (atomic_fetch_add(&failures, 1) < 60) { printf("%s:%d: %s: ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static content con;
enum { SEEDS = 20, WORKERS = 4, WALK_N = 1025 };

/* Where can one walk to from the start? Slopes under 42 degrees, wading up to 1.2 m. As test_world has it */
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
#undef AT
    free(queue); return seen;
}

/* One seed: the terrain twice, whole and in rows from the far end, and what stands on it */
static void check_seed(u64 seed, terrain *t, terrain *again) {
    const unsigned long long id = seed;
    terrain_generate(t, seed, MAP_DRY);
    for (int part = 7; part >= 0; part--) terrain_rows(again, seed, MAP_DRY, part * TERRAIN_N / 8, (part + 1) * TERRAIN_N / 8);
    terrain_finish(again);
    CHECK(!memcmp(t, again, sizeof *t), "seed %llu: a second run in rows from the far end gives another basin", id);
    CHECK(t->map == MAP_DRY && t->seed == seed, "seed %llu: map %d", id, t->map);

    long wet = 0; float top = -1e9f, bottom = 1e9f, inner = -1e9f;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) {
        const u32 s = t->splat[i]; int sum = 0; for (int k = 0; k < 8; k++) sum += (int)(s >> 4 * k & 15);
        if (sum != 15 || t->biome[i] != BIOME_SAVANNA || !isfinite(t->height[i])) { CHECK(0, "seed %llu, sample %d: weights %d, biome %d", id, i, sum, t->biome[i]); break; }
        const int x = i % TERRAIN_N, z = i / TERRAIN_N;
        top = maxf(top, t->height[i]); bottom = minf(bottom, t->height[i]); wet += t->height[i] < 0;
        if (mini(mini(x, z), mini(TERRAIN_N - 1 - x, TERRAIN_N - 1 - z)) > 70) inner = maxf(inner, t->height[i]);
    }
    /* Dry land with some water: a lake of 4 m, no sea and no mountains */
    CHECK(bottom > -6 && bottom < -3 && inner < 90 && top < 260, "seed %llu: heights %f..%f, %f inside the rim", id, bottom, top, inner);
    CHECK(wet > TERRAIN_N * TERRAIN_N / 400 && wet < TERRAIN_N * TERRAIN_N / 20, "seed %llu: %ld samples under water", id, wet);

    poi pois[MAX_POIS]; const int n = terrain_pois(t, pois);
    CHECK(n >= 20 && pois[0].kind == POI_START && pois[1].kind == POI_CLIMATE_STATION, "seed %llu: %d pois", id, n);
    int kinds = 0;
    u8 *seen = walkable_from_start(t, pois);
    for (int i = 0; i < n; i++) {
        const poi *p = pois + i; kinds |= 1 << p->kind;
        CHECK(p->biome == BIOME_SAVANNA && p->pos.y > 1.3f && fabsf(p->pos.x) < WORLD_HALF - 200 && fabsf(p->pos.z) < WORLD_HALF - 200, "seed %llu: %s at %.0f %.0f, height %.1f", id, poi_names[p->kind], p->pos.x, p->pos.z, p->pos.y);
        for (int k = 0; k < 32; k++) {
            const float an = (float)k * 0.196f, r = p->radius * 0.8f * (float)(k % 4 + 1) / 4, h = terrain_height(t, p->pos.x + r * cosf(an), p->pos.z + r * sinf(an));
            CHECK(h > 0.5f && fabsf(h - p->pos.y) < 0.6f, "seed %llu: the yard of %s at %.0f %.0f is wet or not flat: %.1f", id, poi_names[p->kind], p->pos.x, p->pos.z, h);
        }
        for (int k = 0; k < i; k++) CHECK(v3_dist(p->pos, pois[k].pos) > p->radius + pois[k].radius + 5, "seed %llu: %s and %s overlap", id, poi_names[p->kind], poi_names[pois[k].kind]);
        CHECK(seen[(int)((p->pos.z + WORLD_HALF) / 4 + 0.5f) * WALK_N + (int)((p->pos.x + WORLD_HALF) / 4 + 0.5f)], "seed %llu: %s at %.0f %.0f can't be reached", id, poi_names[p->kind], p->pos.x, p->pos.z);
    }
    CHECK(kinds == (1 << POI_KIND_COUNT) - 1, "seed %llu: kinds %x", id, kinds);
    /* Nobody walks out of the map: the escarpment closes all four edges */
    int out = 0;
    for (int i = 0; i < WALK_N; i++) out += seen[i] + seen[i * WALK_N] + seen[(WALK_N - 1) * WALK_N + i] + seen[i * WALK_N + WALK_N - 1];
    CHECK(!out, "seed %llu: the edge can be reached at %d places", id, out);
    free(seen);
    /* Whoever arrives sees water to drink */
    float water = 1e9f;
    for (float x = -120; x <= 120; x += 2) for (float z = -120; z <= 120; z += 2) if (terrain_height(t, pois[0].pos.x + x, pois[0].pos.z + z) < -0.5f) water = minf(water, hypotf(x, z));
    CHECK(water <= 110 && water > 30, "seed %llu: the nearest water is %.0f m from the start", id, water);
}

typedef struct job { atomic_int *next; } job;
static void *worker(void *arg) {
    const job *j = arg;
    terrain *t = calloc(1, sizeof *t), *again = calloc(1, sizeof *again);
    if (!t || !again) { printf("out of memory\n"); exit(1); }
    for (int seed; (seed = atomic_fetch_add(j->next, 1)) <= SEEDS;) check_seed((u64)seed, t, again);
    free(t); free(again);
    return 0;
}

/* What is set down in the basin: enough of everything, nothing in the water, and the first tools at the start */
static void check_layout(u64 seed) {
    const unsigned long long id = seed;
    terrain *t = calloc(1, sizeof *t); world_layout *l = calloc(1, sizeof *l), *twice = calloc(1, sizeof *twice);
    terrain_generate(t, seed, MAP_DRY); world_populate(l, t, &con); world_populate(twice, t, &con);
    CHECK(!memcmp(l, twice, sizeof *l), "seed %llu: the layout comes out differently the second time", id);
    printf("dry seed %llu: %d pois, %d props, %d loot, %d nodes of which %d trees of the woods\n", id, l->poi_count, l->prop_count, l->loot_count, l->node_count, l->wood_count);
    CHECK(l->prop_count > 2000 && l->loot_count > 150 && l->node_count > 15000 && l->node_count < MAX_NODES, "seed %llu: %d props, %d loot, %d nodes", id, l->prop_count, l->loot_count, l->node_count);
    poi again[MAX_POIS]; const int n = terrain_pois(t, again);
    CHECK(n == l->poi_count && !memcmp(again, l->pois, sizeof(poi) * (size_t)n), "seed %llu: terrain_pois and world_populate disagree", id);
    for (int i = 0; i < l->node_count; i++) {
        const node_spawn *s = l->nodes + i; const node_def *d = con.nodes + s->type;
        CHECK(s->type < con.node_count && fabsf(s->pos.x) < WORLD_HALF && fabsf(s->pos.z) < WORLD_HALF && s->scale > 0, "seed %llu: node %d", id, i);
        if (d->min_height >= 0) CHECK(terrain_height(t, s->pos.x, s->pos.z) > 0, "seed %llu: %s in the water", id, d->id);
    }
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

int main(int argc, char **argv) {
    if (content_load(&con, "common/data")) { printf("content: %s\n", con.error); return 1; }
    test_climate();
    if (argc > 1) check_layout(strtoull(argv[1], 0, 0));
    else {
        atomic_int next = 1; job j = { &next }; pthread_t threads[WORKERS]; int started[WORKERS] = { 0 };
        for (int i = 1; i < WORKERS; i++) started[i] = !pthread_create(&threads[i], 0, worker, &j);
        worker(&j);
        for (int i = 1; i < WORKERS; i++) if (started[i]) pthread_join(threads[i], 0);
        check_layout(1); check_layout(7);
    }
    printf("test_dry: %d failures\n", atomic_load(&failures));
    return atomic_load(&failures) != 0;
}
