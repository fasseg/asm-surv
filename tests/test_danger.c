/* How dangerous each creature is to somebody who has just begun: in starting clothes, with a stone hatchet, on open
 * ground by day. Real numbers from common/data. DANGER_TABLE=1 prints how long they live, fighting and running away. */
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>

static content C;
static int failures;
#define CHECK(x, ...) do { if (!(x)) { failures++; printf("FAIL %s:%d %s: ", __func__, __LINE__, #x); printf(__VA_ARGS__); putchar('\n'); } } while (0)
enum { SEEDS = 5, LIMIT = 120 };
typedef enum plan { FIGHT, RUN } plan;
typedef struct outcome { float seconds, health, lowest; int dead, killed; } outcome;

static int item_of(const char *id) { return content_find_item(&C, id); }
static int kind_of(const char *id) { return content_find_creature(&C, id); }

/* Flat, empty, at noon in clear weather. Nothing comes by itself */
static sim *field(u64 seed) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) die("out of memory");
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = 20; t->splat[i] = 0xf00; t->biome[i] = BIOME_FOREST; }
    sim *s = sim_create_on(&C, 7, t);
    phys_destroy(s->phys);
    s->phys = phys_create(s->ground);
    s->layout->prop_count = s->layout->node_count = s->layout->poi_count = s->layout->loot_count = 0;
    s->piece_top = s->device_top = s->container_top = 0;
    memset(s->pieces, 0, sizeof s->pieces); memset(s->devices, 0, sizeof s->devices); memset(s->containers, 0, sizeof s->containers);
    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].def = s->pieces[i].device = NONE16;
    s->rng = rng_seed(seed);
    s->cheats.no_weather = 1;
    s->time = (0.5 - 0.33) * DAY_SECONDS;
    s->players[0].body.pos = v3(0, 20, 0);
    return s;
}
static void arm(sim *s, const char *weapon) { s->players[0].bag[1] = stack_make(&C, item_of(weapon), 1, 50); s->players[0].hotbar = 1; }

/* The way somebody plays who knows the keys and no tricks: goes for it and swings, or turns and runs */
static sim_input hands(const sim *s, int foe, plan what) {
    const player *p = &s->players[0];
    const creature *c = &s->creatures[foe];
    const creature_def *d = &C.creatures[c->def];
    const vec3 to = v3_sub(v3_add(c->body.pos, v3(0, d->height * 0.6f, 0)), player_eye(s, 0));
    const float flat = hypotf(to.x, to.z);
    sim_input in = { .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, flat) };
    if (what == RUN) { in.yaw += PI_F; in.pitch = 0; in.move_z = -1; in.sprint = 1; return in; }
    const float gap = flat - d->radius;
    in.move_z = gap > 1.3f ? -1 : gap < 0.6f ? 1 : 0;
    in.sprint = gap > 4 && p->life.stamina > 40;
    in.attack = gap < 2.2f && p->swing <= 0;
    return in;
}

static outcome meet(const char *id, const char *weapon, plan what, float from, u64 seed) {
    sim *s = field(seed);
    const int def = kind_of(id);
    const creature_def *d = &C.creatures[def];
    if (weapon) arm(s, weapon);
    const int foe = creature_spawn(s, def, v3(0, 20 + (d->flying ? 6 : 0.1f), -from), 0);
    s->creatures[foe].yaw = s->creatures[foe].target_yaw = PI_F;
    if (what == RUN) { s->creatures[foe].mode = CM_CHASE; s->creatures[foe].timer = 9; }     /* it is after them already */
    outcome o = { .lowest = 100 };
    int t = 0;
    for (; t < LIMIT * SIM_HZ && !s->players[0].life.dead; t++) {
        if (!s->creatures[foe].used || s->creatures[foe].mode == CM_DEAD) { o.killed = s->creatures[foe].used; break; }
        const sim_input in = hands(s, foe, what);
        sim_tick(s, &in, 1, 0, 0);
        o.lowest = minf(o.lowest, s->players[0].life.health);
    }
    o.seconds = (float)t / SIM_HZ;
    o.dead = s->players[0].life.dead;
    o.health = s->players[0].life.health;
    sim_destroy(s);
    return o;
}

/* Several times over: how many of them died, and in the middle of them how long it took and how low their health got */
typedef struct odds { int died, killed; float seconds, lowest; } odds;
static int by_size(const void *a, const void *b) { const float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static odds meet_all(const char *id, const char *weapon, plan what, float from) {
    odds r = { 0 };
    float seconds[SEEDS], low[SEEDS];
    for (u64 k = 0; k < SEEDS; k++) {
        const outcome o = meet(id, weapon, what, from, k + 1);
        r.died += o.dead; r.killed += o.killed;
        seconds[k] = o.seconds; low[k] = o.lowest;
    }
    qsort(seconds, SEEDS, sizeof *seconds, by_size); qsort(low, SEEDS, sizeof *low, by_size);
    r.seconds = seconds[SEEDS / 2]; r.lowest = low[SEEDS / 2];
    return r;
}

/* A scout watches, calls and stings. It gives everybody the time to do something about it */
static void test_scout(void) {
    const odds f = meet_all("drone_scout", "hatchet_stone", FIGHT, 18), r = meet_all("drone_scout", "hatchet_stone", RUN, 8);
    CHECK(f.died == 0 && f.killed >= SEEDS - 1, "fighting it %d of %d die, %d win", f.died, SEEDS, f.killed);
    CHECK(r.died == 0 && r.lowest > 50, "running %d of %d die, health falls to %.0f", r.died, SEEDS, (double)r.lowest);
    const odds a = meet_all("drone_assault", "hatchet_stone", FIGHT, 18);
    CHECK(a.died == SEEDS && a.seconds < 12, "an assault drone stays deadly: %d of %d in %.0f s", a.died, SEEDS, (double)a.seconds);
}

/* Creatures of that kind that are about */
static int about(const sim *s, const char *id) { int n = 0; for (int i = 0; i < s->creature_top; i++) n += s->creatures[i].used && s->creatures[i].mode != CM_DEAD && s->creatures[i].def == kind_of(id); return n; }
static void hush(float density[]) { for (int i = 0; i < C.creature_count; i++) { density[i] = C.creatures[i].density; C.creatures[i].density = 0; } }
static void unhush(const float density[]) { for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = density[i]; }

/* The forest of seed 7 by day, where a tester was dead after 12 seconds. He stands there and does nothing */
static void test_forest(void) {
    float density[MAX_CREATURE_DEFS];
    hush(density);
    sim *s = sim_create(&C, 7, MAP_REGION, 0);
    s->time = (11 / 24.0 - 0.33) * DAY_SECONDS;
    s->cheats.no_weather = 1;
    s->players[0].body.pos = v3(0, terrain_height(s->ground, 0, -120) + 0.1f, -120);
    for (int t = 0; t < 30; t++) sim_tick(s, 0, 0, 0, 0);
    creature_spawn(s, kind_of("drone_scout"), v3_add(s->players[0].body.pos, v3(0, 6, -8)), 0);
    s->creatures[0].yaw = s->creatures[0].target_yaw = PI_F;
    int heavy = 0;
    for (int t = 0; t < 60 * SIM_HZ && !s->players[0].life.dead; t++) { sim_tick(s, 0, 0, 0, 0); heavy = maxi(heavy, about(s, "drone_assault")); }
    CHECK(s->players[0].life.health > 50 && s->players[0].life.health < 100, "a minute under a scout: health %.0f", (double)s->players[0].life.health);
    CHECK(!heavy, "%d assault drones on the first day", heavy);
    sim_destroy(s);
    unhush(density);
}

/* What a scout calls, by day, region and distance from the start */
static int called(int day, biome where, float from_start, double joined) {
    sim *s = field(3);
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = (u8)where;
    s->layout->pois[0] = (poi){ .kind = POI_START, .pos = v3(from_start, 20, 0) };
    s->layout->poi_count = 1;
    s->time += (day - 1) * DAY_SECONDS;
    if (joined > 0) { sim_go_online(s); s->tick += (u64)(joined * DAY_SECONDS * SIM_HZ); }
    s->players[0].cheats.god = 1;
    creature_spawn(s, kind_of("drone_scout"), v3(0, 26, -12), 0);
    s->creatures[0].yaw = s->creatures[0].target_yaw = PI_F;
    int most = 0;
    for (int t = 0; t < 45 * SIM_HZ; t++) { sim_tick(s, 0, 0, 0, 0); most = maxi(most, about(s, "drone_assault")); }
    sim_destroy(s);
    return most;
}
static void test_early(void) {
    float density[MAX_CREATURE_DEFS];
    hush(density);
    const int d = C.creatures[kind_of("drone_assault")].from_day;
    CHECK(!called(1, BIOME_FOREST, 1300, 0), "in a forest on day 1");
    CHECK(!called(1, BIOME_DESERT, 400, 0), "near the start on day 1");
    CHECK(called(1, BIOME_DESERT, 1300, 0) >= 1, "not in its own region far out on day 1");
    CHECK(called(d, BIOME_FOREST, 400, 0) >= 1, "still not on day %d", d);
    CHECK(called(d, BIOME_FOREST, 400, 0) <= 2, "more and more of them");
    CHECK(!called(30, BIOME_FOREST, 400, 0.01), "a newcomer to a server that has run for a month");
    CHECK(called(30, BIOME_FOREST, 400, d) >= 1, "and once they are no newcomer any more");
    unhush(density);
    /* The strongest raid there is, on a base near the start */
    for (int late = 0; late < 2; late++) {
        int strong = 0, all = 0;
        for (u64 k = 0; k < 4; k++) {
            sim *s = field(k + 1);
            s->layout->pois[0] = (poi){ .kind = POI_START, .pos = v3(300, 20, 0) };
            s->layout->poi_count = 1;
            s->time += (late ? 9 : 2) * DAY_SECONDS;
            s->players[0].cheats.god = s->players[0].cheats.build_free = 1;
            const sim_cmd build = { .kind = CMD_BUILD, .trusted = 1, .a = (u32)content_find_piece(&C, "foundation_wood"), .pos = v3(0, 20.3f, -4) };
            sim_tick(s, 0, 0, &build, 1);
            raid_start(s, 0, 100);
            int most = 0, any = 0;
            for (int t = 0; t < 60 * SIM_HZ; t++) { sim_tick(s, 0, 0, 0, 0); most = maxi(most, about(s, "drone_assault")); int n = 0; for (int i = 0; i < s->creature_top; i++) n += s->creatures[i].used && s->creatures[i].raid; any = maxi(any, n); }
            strong += most; all += any;
            sim_destroy(s);
        }
        CHECK(all > 8 && (late ? strong > 0 : !strong), "a raid %s: %d assault drones among %d", late ? "on day 10" : "on day 3", strong, all);
    }
    /* A radio tower in the forest near the start: who holds it? */
    for (int late = 0; late < 2; late++) {
        int strong = 0, any = 0;
        for (u64 k = 0; k < 12; k++) {
            sim *s = field(k + 1);
            s->layout->pois[0] = (poi){ .kind = POI_START, .pos = v3(500, 20, 0) };
            s->layout->pois[1] = (poi){ .kind = POI_RADIO_TOWER, .radius = 20, .pos = v3(0, 20, 110) };
            s->layout->poi_count = 2;
            s->time += late * 10 * DAY_SECONDS;
            s->players[0].cheats.god = 1;
            for (int t = 0; t < 40 * SIM_HZ; t++) sim_tick(s, 0, 0, 0, 0);
            strong += about(s, "drone_assault") + about(s, "scavenger_heavy");
            any += about(s, "drone_scout") + about(s, "scavenger");
            sim_destroy(s);
        }
        CHECK(any > 5 && (late ? strong > 0 : !strong), "%s: %d too strong, %d others", late ? "later" : "day 1", strong, any);
    }
}

/* Who bites stands where it is seen. Nose and brow of the models as they stand, in metres ahead and above the ground */
static const struct { const char *id; float ahead, high; } heads[] = { { "wolf", 0.55f, 0.88f }, { "boar", 0.54f, 0.75f }, { "bear", 0.83f, 1.2f }, { "crawler", 0.45f, 0.58f }, { "mutant", 0.25f, 1.5f } };
static sim *bitten(const char *id, int *foe, const char *weapon) {
    sim *s = field(5);
    arm(s, weapon);
    const creature_def *d = &C.creatures[kind_of(id)];
    *foe = creature_spawn(s, kind_of(id), v3(0, 20.1f, -9), 0);
    s->creatures[*foe].yaw = s->creatures[*foe].target_yaw = PI_F;
    s->creatures[*foe].hp = d->hp;
    return s;
}
static void keep_at_it(sim *s, int foe) {        /* whole, and with nothing else on its mind */
    s->creatures[foe].mode = CM_CHASE; s->creatures[foe].timer = 9;
    s->creatures[foe].home = s->creatures[foe].body.pos;
    s->creatures[foe].hp = C.creatures[s->creatures[foe].def].hp;
}
static void test_in_view(void) {
    for (int k = 0; k < (int)COUNT(heads); k++) {
        int foe;
        sim *s = bitten(heads[k].id, &foe, "hatchet_stone");
        const creature *c = &s->creatures[foe];
        s->players[0].cheats.god = 1;
        float near = 1e9f, low = 0, off = 0;
        int blows = 0;
        for (int t = 0; t < 12 * SIM_HZ; t++) {
            keep_at_it(s, foe);
            sim_tick(s, 0, 0, 0, 0);
            if (t < 4 * SIM_HZ) continue;
            const vec3 to = v3_sub(c->body.pos, s->players[0].body.pos), nose = v3_mad(to, look_dir(c->yaw, 0), heads[k].ahead);
            near = minf(near, hypotf(to.x, to.z));
            low = maxf(low, (1.65f - heads[k].high) / hypotf(nose.x, nose.z));
            off = maxf(off, fabsf(remainderf(atan2f(to.x, to.z) - c->yaw, 2 * PI_F)));
            for (int e = 0; e < s->event_count; e++) blows += s->events[e].kind == EV_CREATURE_ATTACK;
        }
        CHECK(low < tanf(31 * PI_F / 180), "%s comes to %.2f m, its head is %.0f degrees below", heads[k].id, (double)near, (double)(atanf(low) * 180 / PI_F));     /* r.fov is 62 */
        CHECK(blows >= 3 && off < 0.3f, "%s: %d blows, looks %.1f away", heads[k].id, blows, (double)off);
        /* Its blow arrives, and that of an axe swung from the same spot */
        s->players[0].cheats.god = 0;
        const float health = s->players[0].life.health;
        int hits = 0;
        for (int t = 0; t < 4 * SIM_HZ; t++) {
            keep_at_it(s, foe);
            sim_input in = hands(s, foe, FIGHT);
            in.move_z = in.sprint = 0; in.attack = 1;
            s->players[0].life.health = maxf(s->players[0].life.health, 50);
            sim_tick(s, &in, 1, 0, 0);
            for (int e = 0; e < s->event_count; e++) hits += s->events[e].kind == EV_HIT_CREATURE;
        }
        CHECK(s->players[0].life.health < health - 10, "%s bites the air", heads[k].id);
        CHECK(hits >= 3, "%s is out of an axe's reach at %.2f m: %d hits", heads[k].id, (double)near, hits);
        /* Whoever walks into it has room again a moment later */
        s->players[0].cheats.god = 1;
        s->creatures[foe].body.pos = v3_add(s->players[0].body.pos, v3(0, 0.1f, -0.6f));
        for (int t = 0; t < 2 * SIM_HZ; t++) { keep_at_it(s, foe); sim_tick(s, 0, 0, 0, 0); }
        CHECK(v3_dist(c->body.pos, s->players[0].body.pos) > near - 0.6f, "%s stays inside whom it bites", heads[k].id);
        sim_destroy(s);
    }
}

/* No weapon holds anything still for good */
static void test_stagger(void) {
    static const char *const weapons[] = { "club", "hatchet_stone", "mace", "bone_dagger" };
    for (int k = 0; k < (int)COUNT(heads); k++) for (int w = 0; w < (int)COUNT(weapons); w++) {
        int foe, staggered = 0, blows = 0, hurt = 0;
        sim *s = bitten(heads[k].id, &foe, weapons[w]);
        for (int t = 0; t < 14 * SIM_HZ; t++) {
            keep_at_it(s, foe);
            s->players[0].life.stamina = s->players[0].life.health = 100; s->players[0].life.bleeding = 0;
            const sim_input in = hands(s, foe, FIGHT);
            sim_tick(s, &in, 1, 0, 0);
            staggered += s->creatures[foe].stun > 0;
            for (int e = 0; e < s->event_count; e++) { hurt += s->events[e].kind == EV_PLAYER_HURT; blows += s->events[e].kind == EV_HIT_CREATURE; }
        }
        CHECK(blows > 6 && hurt >= 3, "%s under a %s: %d blows taken, %d dealt", heads[k].id, weapons[w], blows, hurt);
        if (!k && !w) CHECK(staggered > 30, "a club no longer staggers a wolf");
        sim_destroy(s);
    }
}

static void table(void) {
    printf("%-16s | %-34s | %-34s\n", "one of each kind", "fights with a stone hatchet", "runs away, 8 m ahead of it");
    for (int i = 0; i < C.creature_count; i++) {
        const char *id = C.creatures[i].id;
        const odds f = meet_all(id, "hatchet_stone", FIGHT, 18), r = meet_all(id, "hatchet_stone", RUN, 8);
        printf("%-16s | dies %d of %d, wins %d, %5.1f s, low %3.0f | dies %d of %d, %5.1f s, low %3.0f\n", id, f.died, SEEDS, f.killed, (double)f.seconds, (double)maxf(f.lowest, 0),
               r.died, SEEDS, (double)r.seconds, (double)maxf(r.lowest, 0));
        fflush(stdout);
    }
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (getenv("DANGER_TABLE")) { table(); return 0; }
    test_scout();
    test_forest();
    test_early();
    test_in_view();
    test_stagger();
    printf(failures ? "danger: %d failures\n" : "danger: ok\n", failures);
    return failures != 0;
}
