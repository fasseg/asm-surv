/* The caves of whole worlds: where they lie, what is in them, and that one gets in and out. 20 seeds of each map. */
#include "core/def.h"
#include "sim/sim.h"
#include "world/caves.h"
#include "world/plan.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static atomic_int failures;
#define CHECK(ok, ...) do { if (!(ok)) { char line_[512]; snprintf(line_, sizeof line_, __VA_ARGS__); printf("%s:%d: %s\n", __FILE__, __LINE__, line_); atomic_fetch_add(&failures, 1); } } while (0)
static content con;
static atomic_int far_starts;         /* worlds whose first cave is further than CAVE_EARLY_FAR from the start */
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static vec3 out_of(const cave *c, float lx, float ly, float lz) { return v3_add(c->pos, yaw_rotate(v3(lx, ly, lz), c->yaw)); }

/* Number, distances, and the ground over them */
static void sites(const terrain *t, const world_plan *p, const char *name) {
    const vec3 home = p->pois[0].pos;
    int early = 0, lairs = 0, far_ones = 0, shapes[8] = { 0 };
    float nearest = 1e9f, apart = 1e9f, thin = 1e9f;
    CHECK(t->cave_count >= 10 && t->cave_count <= 15, "%s: %d caves", name, t->cave_count);
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i]; const cave_shape *sh = cave_shape_of(c);
        const float from_home = hypotf(c->pos.x - home.x, c->pos.z - home.z);
        CHECK(c->shape < cave_shape_count, "%s: cave %d has shape %d", name, i, c->shape);
        shapes[c->shape & 7]++;
        nearest = minf(nearest, from_home);
        early += from_home >= CAVE_EARLY_NEAR && from_home <= CAVE_EARLY_FAR && !c->lair;
        lairs += c->lair; far_ones += from_home > CAVE_LAIR_FAR;
        CHECK(!c->lair || from_home > CAVE_LAIR_FAR, "%s: cave %d has a lair %.0f m from the start", name, i, (double)from_home);
        for (int j = 0; j < i; j++) apart = minf(apart, hypotf(c->pos.x - t->caves[j].pos.x, c->pos.z - t->caves[j].pos.z));
        for (int k = 0; k < p->poi_count; k++) CHECK(hypotf(c->pos.x - p->pois[k].pos.x, c->pos.z - p->pois[k].pos.z) > p->pois[k].radius + 60, "%s: cave %d lies by place %d", name, i, k);
        CHECK(fabsf(c->pos.x) < WORLD_HALF - 180 && fabsf(c->pos.z) < WORLD_HALF - 180, "%s: cave %d lies at the rim", name, i);
        CHECK(c->pos.y > SEA_LEVEL + 3.9f, "%s: the floor of cave %d is at %.1f", name, i, (double)c->pos.y);
        /* Behind the crag the ground is 1.5 m over every ceiling. In front the court is level and nothing stands in the mouth */
        float least = 1e9f;
        for (int k = 0; k < sh->volume_count; k++) {
            const cave_volume *v = &sh->volumes[k];
            for (float lz = v->lo.z - CAVE_GROW; lz <= minf(v->hi.z + CAVE_GROW, -CAVE_CRAG); lz += 0.25f) for (float lx = v->lo.x - CAVE_GROW; lx <= v->hi.x + CAVE_GROW; lx += 0.25f) {
                const vec3 at = out_of(c, lx, 0, lz);
                least = minf(least, terrain_height(t, at.x, at.z) - c->pos.y - v->hi.y);
            }
        }
        CHECK(least >= 1.5f, "%s: cave %d has %.2f m of ground over a ceiling", name, i, (double)least);
        thin = minf(thin, least);
        for (float lz = 0; lz <= 3; lz += 0.5f) for (float lx = -sh->mouth_half; lx <= sh->mouth_half; lx += 0.35f) {
            const vec3 at = out_of(c, lx, 0, lz); const float h = terrain_height(t, at.x, at.z);
            CHECK(h < c->pos.y + 0.02f && h > c->pos.y - 0.6f, "%s: cave %d: the ground at %.1f %.1f before the mouth is %.2f off the floor", name, i, (double)lx, (double)lz, (double)(h - c->pos.y));
        }
    }
    /* One that a newcomer finds. Where the start lies far out on the plain of the basin the nearest hillside is further than hoped */
    const float first = hypotf(t->caves[0].pos.x - home.x, t->caves[0].pos.z - home.z);
    CHECK(nearest >= CAVE_EARLY_NEAR && !t->caves[0].lair && (early >= 1 || (t->map == MAP_DRY && first < 800)), "%s: no cave without a lair %g to %g m from the start, the nearest is at %.0f", name, (double)CAVE_EARLY_NEAR, (double)CAVE_EARLY_FAR, (double)nearest);
    if (!early) atomic_fetch_add(&far_starts, 1);
    CHECK(apart >= CAVE_APART, "%s: two caves %.0f m from each other", name, (double)apart);
    CHECK(far_ones < 4 || (lairs >= far_ones / 2 - 1 && lairs <= far_ones / 2 + 1), "%s: %d lairs in %d caves away from the start", name, lairs, far_ones);
    printf("%s: %2d caves, shapes %d %d %d %d, %d lairs, nearest %4.0f m, least apart %4.0f m, least cover %.2f m\n", name, t->cave_count, shapes[0], shapes[1], shapes[2], shapes[3], lairs, (double)nearest, (double)apart, (double)thin);
}

/* What is in them, and that everything else keeps out of their way */
static void contents(const terrain *t, const world_layout *l, const char *name) {
    static _Thread_local decor list[512];
    const int first_node = l->node_count - l->cave_nodes;
    int node = first_node, loot = l->loot_count, ores[MAX_NODE_DEFS] = { 0 }, hard = 0;
    for (int i = 0; i < t->cave_count; i++) for (int k = 0; k < cave_shape_of(&t->caves[i])->spot_count; k++) loot -= cave_shape_of(&t->caves[i])->spots[k].use == CAVE_LOOT;
    CHECK(l->node_count < MAX_NODES && l->loot_count < MAX_LOOT && l->prop_count < MAX_PROPS, "%s: %d nodes, %d loot, %d props: a list is full", name, l->node_count, l->loot_count, l->prop_count);
    for (int i = 0; i < first_node; i++) CHECK(cave_in(t, v3_add(l->nodes[i].pos, v3(0, 0.5f, 0))) < 0 && cave_mouth(t, l->nodes[i].pos.x, l->nodes[i].pos.z) < 0, "%s: node %d, %s, is in a cave or before its mouth", name, i, con.nodes[l->nodes[i].type].id);
    for (int i = 0; i < loot; i++) CHECK(cave_mouth(t, l->loot[i].pos.x, l->loot[i].pos.z) < 0, "%s: loot %d is before a mouth", name, i);
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i]; const cave_shape *sh = cave_shape_of(c);
        int model = 0, easy = 0, mined = 0, glow = 0, things = 0;
        for (int k = 0; k < l->prop_count; k++) {
            const prop *q = &l->props[k]; const char *id = con.models[q->model].id;
            if (v3_dist(q->pos, c->pos) < 0.01f && !strcmp(id, sh->model)) { model++; continue; }
            const int in = cave_in(t, v3_add(q->pos, v3(0, 0.3f, 0))) == i;
            glow += in && !strcmp(id, "cave_fungus"); things += in && strcmp(id, "cave_fungus");
            CHECK(in ? !strncmp(id, "cave_", 5) : cave_mouth(t, q->pos.x, q->pos.z) != i, "%s: cave %d: a %s %s", name, i, id, in ? "inside" : "before the mouth");
        }
        CHECK(model == 1, "%s: cave %d has %d models", name, i, model);
        for (int k = 0; k < sh->spot_count; k++) {
            const cave_spot *q = &sh->spots[k]; const vec3 at = out_of(c, q->pos.x, q->pos.y, q->pos.z);
            if (q->use == CAVE_ORE) {
                const node_spawn *n = &l->nodes[mini(node, l->node_count - 1)]; const node_def *d = &con.nodes[n->type];
                CHECK(node < l->node_count && hypotf(n->pos.x - at.x, n->pos.z - at.z) < 0.01f && fabsf(n->pos.y - at.y) < 0.4f && d->tool == TOOL_MINE, "%s: cave %d: no ore at spot %d", name, i, k);
                CHECK(d->density[terrain_biome(t, c->pos.x, c->pos.z)] > 0, "%s: cave %d: %s is not of that land", name, i, d->id);
                CHECK(v3_dist(node_up(t, n, &con), v3(0, 1, 0)) < 1e-6f, "%s: cave %d: the ore at spot %d leans", name, i, k);
                easy += d->min_power <= 1; mined++; ores[n->type]++; hard += d->min_power > 1; node++;
            } else if (q->use == CAVE_LOOT) {
                const loot_spawn *x = &l->loot[mini(loot, l->loot_count - 1)];
                CHECK(loot < l->loot_count && v3_dist(x->pos, at) < 0.01f && x->table < con.loot_count && strncmp(con.loot[x->table].id, "creature", 8), "%s: cave %d: no loot at spot %d", name, i, k);
                loot++;
            }
        }
        CHECK(easy >= 2 && mined >= 4 && glow >= 1 && things >= 1, "%s: cave %d has %d ores, %d of them for a pick of stone, %d lights, %d things", name, i, mined, easy, glow, things);
        /* Nothing to look at grows where the ground is cut */
        for (int set = 0; set < 2; set++) for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) {
            const float x0 = (floorf(c->pos.x / DECOR_CELL) + (float)dx) * DECOR_CELL, z0 = (floorf(c->pos.z / DECOR_CELL) + (float)dz) * DECOR_CELL;
            const int n = world_decor(t, x0, z0, DECOR_CELL, set, list, COUNT(list));
            for (int k = 0; k < n; k++) CHECK(cave_mouth(t, list[k].pos.x, list[k].pos.z) < 0, "%s: cave %d: a %s grows before the mouth", name, i, decor_models[list[k].kind]);
        }
    }
    CHECK(node == l->node_count && loot == l->loot_count, "%s: %d of %d nodes and %d of %d loot are behind the caves' own", name, l->node_count - node, l->node_count, l->loot_count - loot, l->loot_count);
    if (getenv("ORES")) { printf("%s: ore", name); for (int i = 0; i < con.node_count; i++) if (ores[i]) printf(" %s %d", con.nodes[i].id, ores[i]); printf(", %d of %d need metal\n", hard, l->cave_nodes); }
}

static void check_world(u64 seed, world_map map, terrain *t) {
    char name[64]; snprintf(name, sizeof name, "%s %2llu", map_ids[map], (unsigned long long)seed);
    const double t0 = now();
    terrain_generate(t, seed, map, WORLD_GEN);
    const double took = now() - t0;
    world_plan *p = plan_create(seed, map, WORLD_GEN);
    sites(t, p, name);
    world_layout *l = calloc(1, sizeof *l);
    world_populate(l, t, &con);
    contents(t, l, name);
    free(l);
    if (getenv("TIMES")) printf("%s: %.0f ms\n", name, took);
    free(p);
}

enum { SEEDS = 20 };
static atomic_int next;
static int first_seed = 1, seeds = SEEDS;
static void *worker(void *arg) {
    (void)arg;
    terrain *t = calloc(1, sizeof *t);
    if (!t) { printf("out of memory\n"); exit(1); }
    for (int k; (k = atomic_fetch_add(&next, 1)) < seeds * MAP_COUNT;) check_world((u64)(first_seed + k / MAP_COUNT), (world_map)(k % MAP_COUNT), t);
    free(t);
    return 0;
}

int main(int argc, char **argv) {
    if (content_load(&con, "common/data")) { printf("%s\n", con.error); return 1; }
    if (argc > 1) first_seed = atoi(argv[1]);
    if (argc > 2) seeds = atoi(argv[2]);
    pthread_t th[16]; const int n = clampi(getenv("THREADS") ? atoi(getenv("THREADS")) : 12, 1, 16);
    for (int i = 0; i < n; i++) pthread_create(&th[i], 0, worker, 0);
    for (int i = 0; i < n; i++) pthread_join(th[i], 0);
    if (failures) { printf("%d failures\n", atomic_load(&failures)); return 1; }
    printf("cave worlds: ok. In %d of %d the first cave is further than %g m from the start\n", atomic_load(&far_starts), seeds * MAP_COUNT, (double)CAVE_EARLY_FAR);
    return 0;
}
