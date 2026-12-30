/* The caves of whole worlds: where they lie, what is in them, and that one gets in and out. 20 seeds of each map. */
#define link unistd_link              /* sim.h has a type of that name */
#include <sys/wait.h>
#include <unistd.h>
#undef link
#include "core/def.h"
#include "sim/sim.h"
#include "world/caves.h"
#include "world/plan.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static atomic_int failures;
#define CHECK(ok, ...) do { if (!(ok)) { char line_[512]; snprintf(line_, sizeof line_, __VA_ARGS__); printf("%s:%d: %s\n", __FILE__, __LINE__, line_); atomic_fetch_add(&failures, 1); } } while (0)
static content con;
static u64 first_seed;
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
            things += in;
            CHECK(in ? !strncmp(id, "cave_", 5) : cave_mouth(t, q->pos.x, q->pos.z) != i, "%s: cave %d: a %s %s", name, i, id, in ? "inside" : "before the mouth");
        }
        for (int k = 0; k < sh->spot_count; k++) glow += sh->spots[k].use == CAVE_LIGHT;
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

/* ---- with the game around them ---- */
static vec3 into(const cave *c, vec3 p) { return yaw_rotate(v3_sub(p, c->pos), -c->yaw); }
/* Air: over the hill, or in a cave */
static int in_air(const terrain *t, vec3 p) { return p.y > terrain_height(t, p.x, p.z) - 0.03f || cave_in(t, p) >= 0; }

/* Everywhere the player's capsule gets to from the hillside below, by steps of half a metre every way: 16 m before the mouth
 * to the far end, and 4 m to each side of the way up. */
enum { GRID_X = 112, GRID_Z = 146, BEFORE = 16 };
#define CELL 0.45f                      /* a little less than a step, so that each one leads on to another */
static u8 been[GRID_Z][GRID_X];
static int came_from[GRID_Z * GRID_X];
static vec3 stood[GRID_Z * GRID_X];
static int cell_of(vec3 l) {
    const int x = (int)floorf(l.x / CELL + 0.5f) + GRID_X / 2, z = (int)floorf(((float)BEFORE - l.z) / CELL + 0.5f);    
    return x < 0 || z < 0 || x >= GRID_X || z >= GRID_Z ? -1 : z * GRID_X + x;
}
static vec3 pace(const phys *p, vec3 from, vec3 dir, int steps) {
    capsule_state b = { .pos = from, .grounded = 1 };
    for (int i = 0; i < steps; i++) {
        b.vel.x = dir.x * 7.5f; b.vel.z = dir.z * 7.5f; b.vel.y = maxf(b.vel.y - 20 * SIM_DT, -50);
        phys_capsule_move(p, &b, 0.35f, 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE);
    }
    return b.pos;
}
static float reached(const cave *c, vec3 at, int *where) {
    float best = 1e9f;
    for (int i = 0; i < GRID_Z * GRID_X; i++) if (been[i / GRID_X][i % GRID_X]) { const float d = hypotf(stood[i].x - at.x, stood[i].z - at.z); if (d < best && fabsf(stood[i].y - at.y) < 1.2f) { best = d; if (where) *where = i; } }
    (void)c;
    return best;
}
static void walk(const sim *s, int k, int dense, const char *name) {
    static int queue[GRID_Z * GRID_X];
    const terrain *t = s->ground; const cave *c = &t->caves[k]; const cave_shape *sh = cave_shape_of(c);
    int first = 0, last = 0, bad = 0, deep = 0;
    memset(been, 0, sizeof been);
    vec3 start = out_of(c, 0, 0, BEFORE - 2); start.y = terrain_height(t, start.x, start.z) + 0.02f;
    const int at0 = cell_of(into(c, start));
    been[at0 / GRID_X][at0 % GRID_X] = 1; stood[at0] = start; came_from[at0] = -1; queue[last++] = at0;
    while (first < last) {
        const int at = queue[first++];
        for (int d = 0; d < 8; d++) {
            const float a = (float)d * PI_F / 4 + c->yaw;
            const vec3 to = pace(s->phys, stood[at], v3(sinf(a), 0, cosf(a)), 4), l = into(c, to);
            const int inside = cave_in(t, v3_add(to, v3(0, 0.3f, 0))) == k;
            /* Nobody is in the rock, under a floor, or on a ledge of the wall */
            const int fine = in_air(t, v3_add(to, v3(0, 0.1f, 0))) && to.y >= terrain_floor(t, to) - 0.02f && (!inside || l.z > -0.6f || l.y > -0.06f);
            const int thrown = fabsf(to.y - stood[at].y) > 1.5f;      /* out of the air of the cave and up onto the hill, say */
            if ((!fine || thrown) && bad++ < 3) CHECK(0, "%s: cave %d: walking, one gets from %.2f %.2f %.2f to %.2f %.2f %.2f of it, %.2f under the hill", name, k, (double)into(c, stood[at]).x, (double)into(c, stood[at]).y, (double)into(c, stood[at]).z, (double)l.x, (double)l.y, (double)l.z, (double)(terrain_height(t, to.x, to.z) - to.y));
            const int next = inside || (l.z > -1 && fabsf(l.x) <= 4) ? cell_of(l) : -1;       /* not over the hill: its cells are those of the cave under it */
            if (next < 0 || been[next / GRID_X][next % GRID_X] || !fine || thrown) continue;
            been[next / GRID_X][next % GRID_X] = 1; stood[next] = to; came_from[next] = at; queue[last++] = next;
            deep += inside && l.z < -3;
        }
    }
    if (getenv("MAP") && atoi(getenv("MAP")) == k) {
        static char pic[GRID_Z][GRID_X + 1];
        for (int z = 0; z < GRID_Z; z++) for (int x = 0; x < GRID_X; x++) {
            const vec3 l = v3((float)(x - GRID_X / 2) * CELL, 0.3f, (float)BEFORE - (float)z * CELL);
            pic[z][x] = been[z][x] ? '.' : cave_in(t, out_of(c, l.x, l.y, l.z)) == k ? '#' : ' ';
        }
        for (int i = 0; i < sh->spot_count; i++) { const int at = cell_of(sh->spots[i].pos); if (at >= 0) pic[at / GRID_X][at % GRID_X] = (char)('0' + sh->spots[i].use); }
        for (int z = 20; z < GRID_Z; z++) printf("%5.1f %s|\n", (double)((float)BEFORE - (float)z * CELL), pic[z]);
    }
    /* Who leans into its walls and slides along them stays inside: the rock holds also where the walls of the model leave a gap */
    for (int i = k % 7, thrown = 0, each = dense ? 2 : 7; i < last && !thrown; i += each) {
        const vec3 from = stood[queue[i]];
        if (cave_in(t, v3_add(from, v3(0, 0.3f, 0))) != k || into(c, from).z > -5) continue;      /* not out by the mouth */
        for (int d = 0; d < 8 && !thrown; d++) {
            const float a = ((float)d + 0.5f) * PI_F / 4 + c->yaw;
            const vec3 to = pace(s->phys, from, v3(sinf(a), 0, cosf(a)), 24);
            thrown = to.y > from.y + 1.6f || cave_in(t, v3_add(to, v3(0, 0.3f, 0))) != k;
            CHECK(!thrown, "%s: cave %d: leaning on a wall one gets from %.2f %.2f %.2f to %.2f %.2f %.2f of it", name, k, (double)into(c, from).x, (double)into(c, from).y, (double)into(c, from).z, (double)into(c, to).x, (double)into(c, to).y, (double)into(c, to).z);
        }
    }
    CHECK(deep > 40, "%s: cave %d: from the hillside below one gets to %d places inside", name, k, deep);
    /* All that is in it is within reach, and from the lair a way leads out again: the one that led in */
    int lair = -1;
    for (int i = 0; i < sh->spot_count; i++) {
        const cave_spot *q = &sh->spots[i]; int where = -1;
        const float far_ = reached(c, out_of(c, q->pos.x, q->pos.y, q->pos.z), &where);
        if (q->use == CAVE_LAIR && lair < 0) lair = where;
        CHECK(far_ < (q->use == CAVE_LAIR ? 0.6f : q->use == CAVE_ORE || q->use == CAVE_LOOT ? 2.2f : 2.5f), "%s: cave %d: spot %d, use %d, is %.2f m from where one gets", name, k, i, q->use, (double)far_);
    }
    if (lair < 0 || deep <= 40) return;
    vec3 at = stood[lair];
    for (int next = came_from[lair], lost = 0; next >= 0 && !lost && into(c, at).z < 4; next = came_from[next]) {      /* to before the mouth: down the slope one slides */
        for (int tries = 0; tries < 6 && hypotf(stood[next].x - at.x, stood[next].z - at.z) > 0.2f; tries++) {
            const vec3 to = v3_sub(stood[next], at); const float far_ = hypotf(to.x, to.z);
            at = pace(s->phys, at, v3(to.x / far_, 0, to.z / far_), far_ > 0.3f ? 2 : 1);
        }
        lost = hypotf(stood[next].x - at.x, stood[next].z - at.z) > 0.6f;
        CHECK(!lost, "%s: cave %d: on the way out one is stuck at %.2f %.2f %.2f of it", name, k, (double)into(c, at).x, (double)into(c, at).y, (double)into(c, at).z);
    }
    const vec3 l = into(c, at);
    CHECK(l.z > 3.4f && at.y > terrain_height(t, at.x, at.z) - 0.1f && at.y < terrain_height(t, at.x, at.z) + 2, "%s: cave %d: the way out ends at %.2f %.2f %.2f of it", name, k, (double)l.x, (double)l.y, (double)l.z);
    /* What falls on the hill over it stays on the hill, but for the mouth, where the ground is open */
    for (float lz = -sh->depth - 2; lz < 2; lz += 3.1f) for (float lx = -sh->half - 2; lx < sh->half + 2; lx += 3.3f) {
        capsule_state b = { .pos = out_of(c, lx, 0, lz) };
        b.pos.y = terrain_height(t, b.pos.x, b.pos.z) + 3;
        for (int i = 0; i < 3 * SIM_HZ; i++) { b.vel.x = b.vel.z = 0; b.vel.y = maxf(b.vel.y - 20 * SIM_DT, -50); phys_capsule_move(s->phys, &b, 0.35f, 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE); }
        const vec3 e = into(c, b.pos);
        const int fell_in = cave_in(t, v3_add(b.pos, v3(0, 0.3f, 0))) >= 0 && b.pos.y < terrain_height(t, b.pos.x, b.pos.z) - 0.3f;
        CHECK(in_air(t, v3_add(b.pos, v3(0, 0.1f, 0))) && b.pos.y >= terrain_floor(t, b.pos) - 0.02f && (!fell_in || e.z > -CAVE_CRAG - 0.5f), "%s: cave %d: dropped at %.1f %.1f of it, a body ends at %.2f %.2f %.2f", name, k, (double)lx, (double)lz, (double)e.x, (double)e.y, (double)e.z);
    }
}

/* Out of the world, body and all */
static void gone(sim *s, int i) {
    creature *it = &s->creatures[i];
    if (!it->used) return;
    if (it->body_id < PHYS_MAX_BODIES) phys_remove(s->phys, it->body_id);
    memset(it, 0, sizeof *it);
    it->body_id = PHYS_NONE; it->target_piece = NONE32; it->target = it->base = NOBODY;
}

/* A hunter finds the way in to the one inside, and out again after the one who left */
static const sim_input still;
static vec3 lair_of(const cave *c) {
    const cave_shape *sh = cave_shape_of(c);
    for (int i = 0; i < sh->spot_count; i++) if (sh->spots[i].use == CAVE_LAIR) return out_of(c, sh->spots[i].pos.x, sh->spots[i].pos.y, sh->spots[i].pos.z);
    return c->pos;
}
static void put_player(sim *s, vec3 at) { player *p = &s->players[0]; p->body.pos = at; p->body.vel = v3(0, 0, 0); p->life.dead = 0; p->life.health = 100; }
static vec3 on_ground(const sim *s, const cave *c, float lx, float lz) { vec3 at = out_of(c, lx, 0, lz); at.y = terrain_height(s->ground, at.x, at.z) + 0.05f; return at; }
static void hunter(sim *s, int k, const char *kind, const char *name) {
    const terrain *t = s->ground; const cave *c = &t->caves[k];
    put_player(s, lair_of(c));
    const int n = creature_spawn(s, content_find_creature(&con, kind), on_ground(s, c, 6, 12), 0);
    CHECK(n >= 0, "%s: no %s", name, kind);
    if (n < 0) return;
    creature *it = &s->creatures[n];
    int ticks = 0, in = 0, out = 0, rock = 0;
    for (; ticks < 45 * SIM_HZ && !in; ticks++) {
        it->mode = CM_CHASE; it->target = 0; it->timer = 9; it->hp = 1e6f;
        sim_tick(s, &still, 1, 0, 0);
        in = cave_in(t, v3_add(it->body.pos, v3(0, 0.3f, 0))) == k && into(c, it->body.pos).z < -3;
        rock += !in_air(t, v3_add(it->body.pos, v3(0, 0.3f, 0)));
    }
    vec3 l = into(c, it->body.pos);
    CHECK(in, "%s: cave %d: a %s did not come in within 45 s, it is at %.1f %.1f %.1f of it", name, k, kind, (double)l.x, (double)l.y, (double)l.z);
    const float took = (float)ticks / SIM_HZ;
    if (!in) it->body.pos = lair_of(c);
    put_player(s, on_ground(s, c, -7, 15));
    for (ticks = 0; ticks < 45 * SIM_HZ && !out; ticks++) {
        it->mode = CM_CHASE; it->target = 0; it->timer = 9; it->hp = 1e6f;
        sim_tick(s, &still, 1, 0, 0);
        l = into(c, it->body.pos);
        out = l.z > 2 && fabsf(it->body.pos.y - terrain_height(t, it->body.pos.x, it->body.pos.z)) < 0.25f;
        rock += !in_air(t, v3_add(it->body.pos, v3(0, 0.3f, 0)));
    }
    CHECK(out, "%s: cave %d: a %s did not come out within 45 s, it is at %.1f %.1f %.1f of it", name, k, kind, (double)l.x, (double)l.y, (double)l.z);
    if (!out && getenv("TRACE")) {
        for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used) printf("  a %s at %.1f %.1f %.1f of it\n", con.pieces[s->pieces[i].def].id, (double)into(c, s->pieces[i].pos).x, (double)into(c, s->pieces[i].pos).y, (double)into(c, s->pieces[i].pos).z);
        printf("  it: mode %d, goal %.1f %.1f %.1f, hp %.0f; the player at %.1f %.1f %.1f, dead %d\n", it->mode, (double)into(c, it->goal).x, (double)into(c, it->goal).y, (double)into(c, it->goal).z, (double)it->hp, (double)into(c, s->players[0].body.pos).x, (double)into(c, s->players[0].body.pos).y, (double)into(c, s->players[0].body.pos).z, s->players[0].life.dead);
    }
    CHECK(!rock, "%s: cave %d: a %s was in the rock for %d ticks", name, k, kind, rock);
    if (getenv("TRACE")) printf("%s: cave %d, %s: a %s is in after %.1f s, out after %.1f s\n", name, k, cave_shape_of(c)->model, kind, (double)took, (double)ticks / SIM_HZ);
    gone(s, n);
}

/* What lives in a cave is there when one comes, inside and on its floor. Nothing that roams the hill is in the rock */
static void dwellers(sim *s, int k, const char *name) {
    const terrain *t = s->ground; const cave *c = &t->caves[k];
    const vec3 den = lair_of(c);
    put_player(s, on_ground(s, c, 0, 118));
    int home = 0, ticks = 0;
    for (; ticks < 40 * SIM_HZ && !home; ticks++) {
        sim_tick(s, &still, 1, 0, 0);
        if (ticks % 30) continue;
        put_player(s, on_ground(s, c, 0, 118));
        for (int i = 0; i < s->creature_top; i++) home += s->creatures[i].used && v3_dist(s->creatures[i].home, den) < 1;
    }
    CHECK(home >= 1 && home <= 3, "%s: cave %d: %d live in it after %d s with somebody 118 m away", name, k, home, ticks / SIM_HZ);
    for (int i = 0; i < 2 * SIM_HZ; i++) sim_tick(s, &still, 1, 0, 0);
    for (int i = 0; i < s->creature_top; i++) {
        const creature *it = &s->creatures[i];
        if (!it->used || it->mode == CM_DEAD) continue;
        const vec3 l = into(c, it->body.pos);
        CHECK(in_air(t, v3_add(it->body.pos, v3(0, 0.3f, 0))), "%s: a %s is in the rock, at %.1f %.1f %.1f of cave %d", name, con.creatures[it->def].id, (double)l.x, (double)l.y, (double)l.z, k);
        if (v3_dist(it->home, den) >= 1) continue;
        CHECK(cave_in(t, v3_add(it->body.pos, v3(0, 0.3f, 0))) == k && l.y > -0.2f && l.y < 1.3f, "%s: cave %d: its %s is at %.1f %.1f %.1f of it", name, k, con.creatures[it->def].id, (double)l.x, (double)l.y, (double)l.z);
        const creature_def *d = &con.creatures[it->def];
        CHECK((d->mind == MIND_PREDATOR || d->mind == MIND_TERRITORIAL) && d->radius <= 0.6f, "%s: cave %d: a %s lives in it", name, k, d->id);
    }
    /* With somebody near nothing comes back */
    for (int i = 0; i < s->creature_top; i++) gone(s, i);
    put_player(s, on_ground(s, c, 0, 40));
    for (int i = 0; i < 8 * SIM_HZ; i++) { sim_tick(s, &still, 1, 0, 0); if (i % 30 == 0) put_player(s, on_ground(s, c, 0, 40)); }
    home = 0;
    for (int i = 0; i < s->creature_top; i++) home += s->creatures[i].used && v3_dist(s->creatures[i].home, den) < 1;
    CHECK(!home, "%s: cave %d: %d came to live in it with somebody 40 m from its mouth", name, k, home);
    for (int i = 0; i < s->creature_top; i++) gone(s, i);
}

static int sees(const sim *s, vec3 from, vec3 to) {         /* as server/net/interest.c looks */
    ray_hit hit;
    const vec3 d = v3_sub(to, from);
    const float len = v3_len(d);
    return !phys_raycast(s->phys, from, v3_mul(d, 1 / len), len - 0.3f, BODY_SOLID, PHYS_NONE, &hit);
}
static int pieces(const sim *s) { int n = 0; for (int i = 0; i < s->piece_top; i++) n += s->pieces[i].used; return n; }
static const char *build(sim *s, const char *id, vec3 at, float yaw) {
    static char why[64];
    const int before = pieces(s);
    s->event_count = 0;
    build_command(s, 0, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)content_find_piece(&con, id), .pos = at, .yaw = yaw });
    why[0] = 0;
    for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_MESSAGE) snprintf(why, sizeof why, "%s", s->events[i].text);
    return pieces(s) > before ? 0 : why[0] ? why : "nothing happened";
}
/* A place to stay for a night and no more: a fire, a bedroll and a box, nothing else, neither from inside nor through the rock.
 * Dry under any sky, and the air of the whole day */
static void living(sim *s, int k, const char *name) {
    const terrain *t = s->ground; const cave *c = &t->caves[k]; const cave_shape *sh = cave_shape_of(c);
    player *p = &s->players[0];
    /* The most open places of the floor, from the walk */
    int open[3] = { -1, -1, -1 }, most[3] = { 0, 0, 0 };
    for (int n = 0; n < 3; n++) for (int i = 0; i < GRID_Z * GRID_X; i++) {
        if (!been[i / GRID_X][i % GRID_X] || cave_in(t, v3_add(stood[i], v3(0, 0.3f, 0))) != k || into(c, stood[i]).z > -4) continue;
        int wide = 0, free_ = 1;
        for (int m = 0; m < n && free_; m++) free_ = open[m] >= 0 && v3_dist(stood[open[m]], stood[i]) > 2.6f;
        for (int q = 0; q < sh->spot_count && free_; q++) free_ = sh->spots[q].use == CAVE_LIGHT || v3_dist(out_of(c, sh->spots[q].pos.x, 0, sh->spots[q].pos.z), stood[i]) > 2.2f;
        if (!free_) continue;
        for (int dz = -3; dz <= 3; dz++) for (int dx = -3; dx <= 3; dx++) { const int x = i % GRID_X + dx, z = i / GRID_X + dz; wide += x >= 0 && z >= 0 && x < GRID_X && z < GRID_Z && been[z][x]; }
        if (wide > most[n]) { most[n] = wide; open[n] = i; }
    }
    CHECK(open[0] >= 0, "%s: cave %d has no open floor", name, k);
    if (open[0] < 0) return;
    for (int i = 0; i < con.research_count; i++) p->known[i] = 1;
    p->cheats.build_free = 1;
    const vec3 floor0 = v3(stood[open[0]].x, c->pos.y, stood[open[0]].z);
    put_player(s, v3_add(floor0, yaw_rotate(v3(0, 0, 1.2f), c->yaw)));
    static const char *const kept[3] = { "campfire", "bed_roll", "chest_wood" };
    static const char *const not_these[] = { "foundation_wood", "wall_wood", "workbench", "bed", "floor_wood" };
    for (size_t i = 0; i < COUNT(not_these); i++) {
        if (content_find_piece(&con, not_these[i]) < 0) continue;
        const char *why = build(s, not_these[i], floor0, c->yaw);
        CHECK(why && !strcmp(why, "Not in a cave"), "%s: cave %d: a %s in it: %s", name, k, not_these[i], why ? why : "built");
    }
    /* From the hill: over the mouth where the ground is thin, and from the side at the height of the room */
    for (int from = 0; from < 3; from++) {
        vec3 at = from == 0 ? out_of(c, 0, 0, -1.5f) : from == 1 ? out_of(c, sh->mouth_half + 2.2f, 1, -3) : out_of(c, 0, sh->mouth_top + 0.2f, -2);
        if (from == 0) at.y = terrain_height(t, at.x, at.z);
        put_player(s, v3_add(at, v3(0, 0.5f, 0)));
        const char *why = build(s, from == 1 ? "wall_wood" : "foundation_wood", at, c->yaw + 0.4f);
        CHECK(why && (from == 1 || !strcmp(why, "Not in a cave")), "%s: cave %d: from outside, way %d: %s", name, k, from, why ? why : "built");
    }
    int built = 0;
    for (int n = 0; n < 3 && open[n] >= 0; n++) {
        const vec3 at = v3(stood[open[n]].x, c->pos.y, stood[open[n]].z);
        put_player(s, v3_add(at, yaw_rotate(v3(0, 0, 1.4f), c->yaw)));
        const char *why = build(s, kept[n], at, c->yaw);
        CHECK(!why, "%s: cave %d: no %s at %.1f %.1f of it: %s", name, k, kept[n], (double)into(c, at).x, (double)into(c, at).z, why);
        built += !why;
    }
    /* Rain, storm and sun stay outside */
    const vec3 in = v3_add(lair_of(c), v3(0, 0.02f, 0));
    put_player(s, in);
    p->cheats.god = 0;
    s->cheats.no_weather = 1;
    s->weather.rain = 1; s->weather.wind = 20; s->weather.dust = 0.8f;
    p->life.wetness = 0; p->caves_seen = 0;
    for (int i = 0; i < 3 * SIM_HZ; i++) { sim_tick(s, &still, 1, 0, 0); p->life.health = 100; p->life.food = p->life.water = 80; }
    CHECK(p->life.sheltered && p->life.wetness < 0.01f && is_sheltered(s, p->body.pos), "%s: cave %d: inside, sheltered %d, wet %.2f", name, k, p->life.sheltered, (double)p->life.wetness);
    CHECK(p->caves_seen == 1u << k, "%s: cave %d: seen %x", name, k, p->caves_seen);
    CHECK(cave_in(t, v3_add(p->body.pos, v3(0, 1, 0))) == k && fabsf(p->body.pos.y - in.y) < 0.1f, "%s: cave %d: who stands in it is at %.2f %.2f %.2f", name, k, (double)into(c, p->body.pos).x, (double)into(c, p->body.pos).y, (double)into(c, p->body.pos).z);
    s->weather.rain = s->weather.wind = s->weather.dust = 0;
    /* The hottest and the coldest hour: inside it is neither, but as the whole day is, and the same at both */
    float air[2], sky[2];
    for (int half = 0; half < 2; half++) {
        s->time = floor(s->time / DAY_SECONDS) * DAY_SECONDS + (half ? 0.1 : 0.6) * DAY_SECONDS;
        put_player(s, in);
        for (int i = 0; i < 20; i++) sim_tick(s, &still, 1, 0, 0);
        air[half] = p->life.air_temp;
        sky[half] = air_temperature(&s->weather, terrain_biome(t, in.x, in.z), s->time, in.y);
    }
    CHECK(fabsf(sky[0] - sky[1]) > 2 && air[0] > minf(sky[0], sky[1]) + 0.8f && air[0] < maxf(sky[0], sky[1]) - 0.8f && fabsf(air[0] - air[1]) < 0.3f, "%s: cave %d: air under the sky %.1f and %.1f, inside %.1f and %.1f", name, k, (double)sky[0], (double)sky[1], (double)air[0], (double)air[1]);
    /* Who is inside is not seen from the hill above, nor through its flank, but from before the mouth: so the server tells of them */
    {
        const vec3 eye_in = out_of(c, 0, 1.6f, -3), deep_in = v3_add(lair_of(c), v3(0, 1.1f, 0));
        vec3 above = lair_of(c), before = out_of(c, 0, 0, 7), beside = out_of(c, sh->half + 6, 0, -sh->depth * 0.5f);
        above.y = terrain_height(t, above.x, above.z) + 1.6f; before.y = terrain_height(t, before.x, before.z) + 1.6f; beside.y = terrain_height(t, beside.x, beside.z) + 1.6f;
        CHECK(!sees(s, above, deep_in) && !sees(s, deep_in, above) && !sees(s, beside, deep_in) && !sees(s, above, eye_in), "%s: cave %d: seen through the rock: %d %d %d %d", name, k, sees(s, above, deep_in), sees(s, deep_in, above), sees(s, beside, deep_in), sees(s, above, eye_in));
        CHECK(sees(s, before, eye_in) && sees(s, eye_in, before), "%s: cave %d: from before the mouth one does not see in, or not out: %d %d", name, k, sees(s, before, eye_in), sees(s, eye_in, before));
    }
    /* What one drops stays, and who dies here leaves their things here and wakes in their bedroll */
    p->cheats.god = 1;
    put_player(s, in);
    const int stone = content_find_item(&con, "stone");
    drop_spawn(s, (item_stack){ .item = (u16)stone, .count = 3 }, v3_add(in, v3(0, 1.2f, 0)), yaw_rotate(v3(0, 1, -2), c->yaw));
    p->bag[0] = (item_stack){ .item = (u16)stone, .count = 5 };
    for (int i = 0; i < 2 * SIM_HZ; i++) sim_tick(s, &still, 1, 0, 0);
    int drops = 0;
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used && v3_dist(s->drops[i].pos, in) < 12) { drops++; CHECK(cave_in(t, v3_add(s->drops[i].pos, v3(0, 0.2f, 0))) == k && fabsf(s->drops[i].pos.y - c->pos.y) < 0.4f, "%s: cave %d: what was dropped lies at %.2f %.2f %.2f of it", name, k, (double)into(c, s->drops[i].pos).x, (double)into(c, s->drops[i].pos).y, (double)into(c, s->drops[i].pos).z); }
    CHECK(drops >= 1, "%s: cave %d: what was dropped is gone", name, k);
    const int before = s->container_top;
    player_drop_corpse(s, 0);
    int left = 0;
    for (int i = before - 1 < 0 ? 0 : s->layout->loot_count; i < s->container_top; i++) if (s->containers[i].used && s->containers[i].kind == 2) { left++; CHECK(cave_in(t, v3_add(s->containers[i].pos, v3(0, 0.3f, 0))) == k, "%s: cave %d: the dead one's things are outside it", name, k); }
    CHECK(left >= 1, "%s: cave %d: the dead leave nothing", name, k);
    if (built >= 2 && open[1] >= 0) {
        u32 bed = NONE32;
        for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && !strcmp(con.pieces[s->pieces[i].def].id, "bed_roll")) bed = (u32)i;
        p->bed_piece = bed; p->life.dead = 1;
        player_respawn(s, 0);
        for (int i = 0; i < SIM_HZ; i++) sim_tick(s, &still, 1, 0, 0);
        CHECK(bed != NONE32 && cave_in(t, v3_add(p->body.pos, v3(0, 1, 0))) == k && fabsf(p->body.pos.y - c->pos.y) < 0.3f, "%s: cave %d: who wakes in their bedroll is at %.2f %.2f %.2f of it", name, k, (double)into(c, p->body.pos).x, (double)into(c, p->body.pos).y, (double)into(c, p->body.pos).z);
    }
    p->cheats.god = 1;
}

static void check_world(u64 seed, world_map map, terrain *t) {
    char name[64]; snprintf(name, sizeof name, "%s %2llu", map_ids[map], (unsigned long long)seed);
    const double t0 = now();
    terrain_generate(t, seed, map, WORLD_GEN);
    const double took = now() - t0;
    world_plan *p = plan_create(seed, map, WORLD_GEN);
    sites(t, p, name);
    sim *s = sim_create_on(&con, seed, t);
    contents(t, s->layout, name);
    s->cheats.no_weather = 1; s->players[0].cheats.god = 1;
    const double t1 = now();
    /* The first of each shape in the first world with every other place to lean from */
    for (int k = 0, had = 0; k < t->cave_count; k++) { walk(s, k, seed == first_seed && !(had >> t->caves[k].shape & 1), name); had |= 1 << t->caves[k].shape; }
    const double t2 = now();
    /* The rest in one cave of each world: all shapes and both kinds come by */
    int one = (int)(seed % (u64)maxi(t->cave_count, 1)), lair = -1;
    for (int k = 0; k < t->cave_count; k++) if (t->caves[(one + k) % t->cave_count].lair && lair < 0) lair = (one + k) % t->cave_count;
    if (t->cave_count) {
        /* The hunt first: what one builds in its ways bars them, as it should */
        if (getenv("HUNT")) for (int k = 0; k < t->cave_count; k++) hunter(s, k, getenv("HUNT"), name);       /* all of them, to look into it */
        else hunter(s, one, seed % 3 == 2 ? "boar" : seed % 3 ? "mutant" : "wolf", name);   /* one with a gun stops where it can shoot */
        walk(s, one, 0, name);
        living(s, one, name);
        if (lair >= 0) dwellers(s, lair, name);
    }
    /* Saved and loaded it is the same world: ore that was mined in a cave, the caves one has seen */
    if (seed == first_seed && t->cave_count && s->layout->cave_nodes) {
        char file[96], error[128] = "";
        snprintf(file, sizeof file, "build/tests/cave_world_%d.sav", (int)map);
        const int ore = s->layout->node_count - 1;
        s->nodes[ore].hp = 0; s->nodes[ore].gone = 1; s->nodes[ore].respawn = 500;
        if (s->nodes[ore].body != PHYS_NONE) { phys_remove(s->phys, s->nodes[ore].body); s->nodes[ore].body = PHYS_NONE; }
        s->players[0].caves_seen = 0x1005;
        const u64 before = sim_hash(s);
        sim *again = sim_create(&con, seed, map, WORLD_GEN);
        CHECK(!sim_save(s, file) && !sim_load(again, file, error, sizeof error), "%s: saving and loading: %s", name, error);
        CHECK(sim_hash(again) == before && again->players[0].caves_seen == 0x1005 && again->nodes[ore].gone && again->gen == WORLD_GEN && again->ground->cave_count == t->cave_count, "%s: the loaded world is another: seen %x, the ore gone %d", name, again->players[0].caves_seen, again->nodes[ore].gone);
        again->players[0].caves_seen = 0x1004;
        CHECK(sim_hash(again) != before, "%s: the caves one has seen are not in the hash", name);
        sim_destroy(again);
        remove(file);
    }
    if (getenv("TIMES")) printf("%s: world %.0f ms, walks %.0f ms, the rest %.0f ms\n", name, took, t2 - t1, now() - t2);
    sim_destroy(s);
    free(p);
}

enum { SEEDS = 20 };
/* Each world in a process of its own: the game keeps scratch of its own, and so they run side by side */
int main(int argc, char **argv) {
    if (content_load(&con, "common/data")) { printf("%s\n", con.error); return 1; }
    const int first = argc > 1 ? atoi(argv[1]) : 1, seeds = argc > 2 ? atoi(argv[2]) : SEEDS, most = clampi(getenv("THREADS") ? atoi(getenv("THREADS")) : 14, 1, 32);
    int running = 0, bad = 0, far_ = 0;
    first_seed = (u64)first;
    setvbuf(stdout, 0, _IOLBF, 0);
    for (int k = 0; k < seeds * MAP_COUNT || running; ) {
        if (k < seeds * MAP_COUNT && running < most) {
            fflush(stdout);
            const pid_t child = fork();
            if (child < 0) { printf("no process\n"); return 1; }
            if (!child) {
                terrain *t = calloc(1, sizeof *t);
                if (!t) { printf("out of memory\n"); _exit(3); }
                check_world((u64)(first + k / MAP_COUNT), (world_map)(k % MAP_COUNT), t);
                fflush(stdout);
                _exit(atomic_load(&failures) ? 1 : atomic_load(&far_starts) ? 2 : 0);
            }
            running++; k++;
            continue;
        }
        int status = 0;
        if (wait(&status) < 0) break;
        running--;
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
        bad += code == 1 || code > 2; far_ += code == 2;
        if (!WIFEXITED(status)) printf("a world ended badly\n");
    }
    if (bad) { printf("cave worlds: FAILED in %d worlds\n", bad); return 1; }
    printf("cave worlds: ok. In %d of %d the first cave is further than %g m from the start\n", far_, seeds * MAP_COUNT, (double)CAVE_EARLY_FAR);
    return 0;
}
