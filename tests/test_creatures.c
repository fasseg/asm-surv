/* Minds, navigation, spawning and raids, on hand-made content and a flat world. */
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* Stand-ins for modules that may not be linked. The real ones win. */
#define WEAK __attribute__((weak))
WEAK void network_command(sim *s, u32 who, const sim_cmd *cmd) { (void)s; (void)who; (void)cmd; }
WEAK void network_tick(sim *s) { (void)s; }
WEAK void rooms_tick(sim *s) { (void)s; }
WEAK const room *room_at(const sim *s, vec3 pos) { (void)s; (void)pos; return 0; }
WEAK int is_sheltered(const sim *s, vec3 pos) { (void)s; (void)pos; return 0; }
WEAK void world_populate(world_layout *w, const terrain *t, const content *c) { (void)w; (void)t; (void)c; }
WEAK void weather_init(weather *w, rng *r) { (void)r; *w = (weather){ .remaining = 1e6f }; }
WEAK void weather_tick(weather *w, rng *r, double time, float dt) { (void)w; (void)r; (void)time; (void)dt; }
WEAK float day_fraction(double time) { return (float)(fmod(time, DAY_SECONDS) / DAY_SECONDS); }
WEAK int day_index(double time) { return (int)(time / DAY_SECONDS); }
WEAK float sun_height(double time) { return -cosf(day_fraction(time) * 2 * PI_F); }
WEAK float air_temperature(const weather *w, biome b, double time, float altitude) { (void)w; (void)b; (void)time; (void)altitude; return 15; }
WEAK float biome_toxicity(const weather *w, biome b, float altitude) { (void)w; (void)b; (void)altitude; return 0; }
WEAK float biome_radiation(biome b) { (void)b; return 0; }
WEAK int roof_above(const sim *s, vec3 pos, u32 ignore) { (void)s; (void)pos; (void)ignore; return 0; }

static int failures;
#define CHECK(x, ...) do { if (!(x)) { failures++; printf("FAIL %s:%d %s: ", __func__, __LINE__, #x); printf(__VA_ARGS__); printf("\n"); } } while (0)

enum { WOLF, BOAR, DEER, THUG, GUNNER, SCOUT, ASSAULT, C_COUNT };
enum { P_WALL, P_DOOR, P_CHEST, P_ALARM, P_COUNT };
#define GROUND_Y 10.0f

static const box shapes[] = { { { 0, 1.45f, 0 }, { 1.5f, 1.45f, 0.1f } }, { { 0.6f, 1.14f, 0 }, { 0.59f, 1.14f, 0.05f } }, { { 0, 0.4f, 0 }, { 0.5f, 0.4f, 0.4f } } };
static content *C;
static sim *S;
static sim_input IN;

static void make_content(void) {
    C = calloc(1, sizeof *C);
    item_def *d = &C->items[0];
    snprintf(d->id, sizeof d->id, "plank");
    d->wear = d->part = d->material = 0xff;
    d->model = d->ammo = d->teaches = NONE16;
    d->stack_max = 100;
    C->item_count = 1;
    const creature_def base = { .attack = ATTACK_MELEE, .damage_type = DMG_SLASH, .loot = NONE16, .weapon_model = NONE16, .model = NONE16, .biomes = 0xff, .hp = 80, .speed = 2, .run_speed = 7, .damage = 10,
                                .attack_rate = 1, .attack_range = 1.4f, .sight = 50, .hearing = 30, .radius = 0.4f, .height = 1, .scale = 1, .group = 1, .density = 20, .night_factor = 1 };
    creature_def *c = C->creatures;
    for (int i = 0; i < C_COUNT; i++) c[i] = base;
    c[WOLF].mind = MIND_PREDATOR; c[WOLF].group = 4; c[WOLF].night_factor = 3; c[WOLF].raid_cost = 4;
    c[BOAR].mind = MIND_TERRITORIAL; c[BOAR].hp = 150;
    c[DEER].mind = MIND_PREY; c[DEER].group = 5; c[DEER].damage = 0;
    c[THUG].mind = MIND_HUMAN; c[THUG].height = 1.8f; c[THUG].run_speed = 5; c[THUG].raid_cost = 5; c[THUG].density = 5;
    c[GUNNER] = c[THUG]; c[GUNNER].attack = ATTACK_GUN; c[GUNNER].damage_type = DMG_BULLET; c[GUNNER].attack_range = 35; c[GUNNER].attack_rate = 2; c[GUNNER].damage = 6; c[GUNNER].raid_cost = 8;
    c[SCOUT].mind = MIND_DRONE; c[SCOUT].flying = 1; c[SCOUT].attack = ATTACK_NONE; c[SCOUT].damage = 0; c[SCOUT].density = 3; c[SCOUT].radius = 0.3f; c[SCOUT].height = 0.4f;
    c[ASSAULT] = c[SCOUT]; c[ASSAULT].attack = ATTACK_BEAM; c[ASSAULT].damage_type = DMG_ENERGY; c[ASSAULT].damage = 8; c[ASSAULT].attack_range = 25; c[ASSAULT].raid_cost = 15; c[ASSAULT].attack_rate = 1.5f;
    static const char *names[] = { "wolf", "boar", "deer", "thug", "gunner", "scout", "assault" };
    for (int i = 0; i < C_COUNT; i++) snprintf(c[i].id, sizeof c[i].id, "%s", names[i]);
    C->creature_count = C_COUNT;
    for (int i = 0; i < 3; i++) {
        C->boxes[i] = shapes[i];
        C->models[i] = (model_def){ .box_first = (u16)i, .box_count = 1, .radius = 2, .height = 3 };
    }
    C->box_count = C->model_count = 3;
    static const u8 shape[] = { SHAPE_WALL, SHAPE_DOOR, SHAPE_PROP, SHAPE_PROP }, device_[] = { DEVICE_NONE, DEVICE_NONE, DEVICE_CONTAINER, DEVICE_ALARM };
    for (int i = 0; i < P_COUNT; i++) {
        C->pieces[i] = (piece_def){ .shape = shape[i], .device = device_[i], .hp = i == P_WALL ? 300 : 80, .model = (u16)mini(i, 2), .research = NONE16, .upgrade_to = NONE16, .strength = 10, .load = 1 };
        snprintf(C->pieces[i].id, sizeof C->pieces[i].id, "piece%d", i);
    }
    C->piece_count = P_COUNT;
}

static void stage_new(void) {
    terrain *t = calloc(1, sizeof *t);
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = GROUND_Y; t->splat[i] = 0xf00; t->biome[i] = BIOME_FOREST; }
    S = sim_create_on(C, 7, t);
    S->layout->prop_count = S->layout->node_count = S->layout->poi_count = S->layout->loot_count = 0;
}

/* The clock does not have to start at midnight */
static double at(double day) { return (day - (double)day_fraction(0)) * DAY_SECONDS; }

/* The player stands at the origin at noon on day 0 */
static void stage(void) {
    phys_destroy(S->phys);
    S->phys = phys_create(S->ground);
    memset(S->creatures, 0, sizeof S->creatures);
    memset(S->projectiles, 0, sizeof S->projectiles);
    memset(S->pieces, 0, sizeof S->pieces);
    memset(S->devices, 0, sizeof S->devices);
    memset(S->containers, 0, sizeof S->containers);
    memset(&S->weather, 0, sizeof S->weather);
    memset(&S->cheats, 0, sizeof S->cheats);
    for (int i = 0; i < MAX_PIECES; i++) S->pieces[i].def = S->pieces[i].device = NONE16;
    for (int i = 0; i < MAX_DROPS; i++) S->drops[i] = (drop){ .stack = EMPTY_STACK };
    for (int i = 0; i < MAX_CREATURES; i++) S->creatures[i].body_id = PHYS_NONE;
    S->piece_top = S->device_top = S->container_top = S->creature_top = S->drop_top = S->projectile_top = 0;
    S->bases[0].raid = 0;
    S->bases[0].heat = S->bases[0].timer = 0;
    S->layout->poi_count = 0;
    S->rng = rng_seed(1);
    S->tick = 1;                    /* so nothing spawns in short tests */
    S->time = at(0.5);
    player *p = &S->players[0];
    p->body = (capsule_state){ .pos = v3(0, GROUND_Y, 0), .grounded = 1, .ground_body = PHYS_NONE };
    p->yaw = p->pitch = 0;
    p->bed_piece = NONE32;
    p->life = (survival){ .health = 100, .stamina = 100, .food = 100, .water = 100, .body_temp = 37 };
    memset(p->skill, 0, sizeof p->skill);
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    IN = (sim_input){ 0 };
    S->event_count = 0;
}

static u32 place(int def, float x, float z, float yaw) {
    const u32 i = (u32)S->piece_top++;
    const piece_def *d = &C->pieces[def];
    S->pieces[i] = (piece){ .def = (u16)def, .used = 1, .on = 1, .device = NONE16, .pos = v3(x, GROUND_Y, z), .yaw = yaw, .hp = d->hp, .stability = 1 };
    S->pieces[i].body = phys_add(S->phys, BODY_PIECE, i, S->pieces[i].pos, yaw, 1, &C->boxes[C->models[d->model].box_first], 1);
    if (d->device != DEVICE_NONE) {
        S->pieces[i].device = (u16)S->device_top;
        S->devices[S->device_top++] = (device){ .used = 1, .kind = d->device, .piece = i, .container = NONE16, .satisfied = 1, .target = NONE32 };
    }
    return i;
}
/* Walls all around x, z with one door towards -z */
static void house(float x, float z) {
    for (int k = -1; k <= 1; k++) {
        place(P_WALL, x + 3 * (float)k, z + 4.5f, 0);
        place(P_WALL, x - 4.5f, z + 3 * (float)k, PI_F / 2);
        place(P_WALL, x + 4.5f, z + 3 * (float)k, PI_F / 2);
        if (k) place(P_WALL, x + 3 * (float)k, z - 4.5f, 0);
    }
    place(P_DOOR, x - 0.6f, z - 4.5f, 0);
    place(P_CHEST, x + 2, z + 2, 0);
}

static int seen[EV_COUNT];
static void step(void) {
    S->event_count = 0;
    creatures_tick(S);
    combat_tick(S); weapon_tick(S, 0, &IN);
    for (int i = 0; i < S->event_count; i++) seen[S->events[i].kind]++;
    S->time += (double)SIM_DT;
    S->tick++;
}
static int live(void) { int n = 0; for (int i = 0; i < MAX_CREATURES; i++) n += S->creatures[i].used && S->creatures[i].mode != CM_DEAD; return n; }
static float gap(int i) { return v3_dist(S->creatures[i].body.pos, S->players[0].body.pos); }

/* --- tests --- */

static void test_around_walls(void) {
    static const int kinds[] = { WOLF, BOAR, THUG };
    /* Whatever its number: the path budget has to reach every creature, not every third */
    for (int slot = 0; slot < 3; slot++) for (size_t k = 0; k < COUNT(kinds); k++) {
        stage();
        S->players[0].cheats.god = 1;
        /* A pocket open to the far side: straight on is a dead end */
        for (int i = -2; i <= 2; i++) place(P_WALL, 3 * (float)i, -6, 0);
        for (int i = 0; i < 3; i++) { place(P_WALL, -7.5f, -7.5f - 3 * (float)i, PI_F / 2); place(P_WALL, 7.5f, -7.5f - 3 * (float)i, PI_F / 2); }
        for (int i = 0; i < slot; i++) creature_spawn(S, kinds[k], v3(600 + 30 * (float)i, GROUND_Y, 600), 0);   /* far away, in the open */
        const int c = creature_spawn(S, kinds[k], v3(0, GROUND_Y, -9), 0);
        CHECK(c == slot, "slot %d", c);
        float best = 1e9f;
        int t = 0;
        for (; t < 60 * 40 && best > 2.2f; t++) {
            S->creatures[c].mode = CM_CHASE;    /* knows where the player is */
            S->creatures[c].timer = 9;
            S->creatures[c].home = S->creatures[c].body.pos;
            step();
            best = minf(best, gap(c));
        }
        CHECK(best <= 2.2f, "%s number %d came no closer than %g", C->creatures[kinds[k]].id, c, (double)best);
        printf("  %s number %d got around the walls in %.1f s\n", C->creatures[kinds[k]].id, c, t / 60.0);
        CHECK(fabsf(S->creatures[c].body.pos.y - GROUND_Y) < 0.5f, "on the ground");
    }
}

static void test_prey(void) {
    stage();
    int herd[4];
    for (int i = 0; i < 4; i++) {
        herd[i] = creature_spawn(S, DEER, v3(-3 + 2 * (float)i, GROUND_Y, -16), 0);
        S->creatures[herd[i]].group = 1;
        S->creatures[herd[i]].yaw = S->creatures[herd[i]].target_yaw = PI_F;     /* towards the player */
    }
    int fled = 0;
    for (int t = 0; t < 60 * 6; t++) { step(); for (int i = 0; i < 4; i++) fled |= (S->creatures[herd[i]].mode == CM_FLEE) << i; }
    CHECK(fled == 15, "the whole herd runs, %x", (unsigned)fled);
    for (int i = 0; i < 4; i++) CHECK(gap(herd[i]) > 30, "deer %d only %g away", i, (double)gap(herd[i]));
    /* Undisturbed they graze and stay together */
    stage();
    S->players[0].life.dead = 1;
    for (int i = 0; i < 4; i++) { herd[i] = creature_spawn(S, DEER, v3(2 * (float)i, GROUND_Y, -30), 0); S->creatures[herd[i]].home = v3(0, GROUND_Y, -30); }
    int moved = 0;
    for (int t = 0; t < 60 * 60; t++) { step(); moved += S->creatures[herd[0]].mode == CM_WANDER; }
    CHECK(moved > 60, "wanders");
    for (int i = 0; i < 4; i++) CHECK(v3_dist(S->creatures[herd[i]].body.pos, v3(0, GROUND_Y, -30)) < 22, "stays with the herd");
}

static void test_predators(void) {
    stage();
    S->players[0].cheats.god = 1;
    int stalked = 0, rushed = 0, hits = 0;
    for (int i = 0; i < 4; i++) {
        const int c = creature_spawn(S, WOLF, v3(-4 + 3 * (float)i, GROUND_Y, -28), 0);
        S->creatures[c].group = 1;
        S->creatures[c].yaw = PI_F;
    }
    memset(seen, 0, sizeof seen);
    for (int t = 0; t < 60 * 45; t++) {
        step();
        for (int i = 0; i < 4; i++) { stalked += S->creatures[i].mode == CM_ALERT; rushed += S->creatures[i].mode == CM_CHASE; }
    }
    hits = seen[EV_CREATURE_ATTACK];
    CHECK(stalked > 100 && rushed > 100 && hits > 3, "stalk %d rush %d bites %d", stalked, rushed, hits);
    /* One that is badly hurt runs */
    stage();
    const int c = creature_spawn(S, WOLF, v3(0, GROUND_Y, -8), 0);
    creature_damage(S, (u32)c, 70, DMG_BULLET, S->players[0].body.pos, 0);
    CHECK(S->creatures[c].mode == CM_FLEE, "mode %d", S->creatures[c].mode);
}

static void test_territorial(void) {
    stage();
    S->players[0].cheats.god = 1;
    const int c = creature_spawn(S, BOAR, v3(0, GROUND_Y, -11), 0);
    S->creatures[c].yaw = PI_F;
    memset(seen, 0, sizeof seen);
    int warned = 0;
    for (int t = 0; t < 60 * 2; t++) { step(); warned |= S->creatures[c].mode == CM_ALERT; CHECK(S->creatures[c].mode != CM_CHASE, "charges without warning"); }
    CHECK(warned && seen[EV_CREATURE_CALL] == 1, "warns");
    for (int t = 0; t < 60 * 6; t++) step();
    CHECK(seen[EV_CREATURE_ATTACK] > 0, "then charges");
    stage();
    const int d = creature_spawn(S, BOAR, v3(0, GROUND_Y, -11), 0);
    S->creatures[d].yaw = PI_F;
    for (int t = 0; t < 60; t++) step();
    S->players[0].body.pos.z = 30;
    for (int t = 0; t < 60 * 5; t++) step();
    CHECK(S->creatures[d].mode <= CM_WANDER, "calms down when left alone, mode %d", S->creatures[d].mode);
}

static void test_humans(void) {
    stage();
    S->players[0].cheats.god = 1;
    for (int i = -3; i <= 3; i++) place(P_WALL, 4 * (float)i, -26, 0);
    const int a = creature_spawn(S, GUNNER, v3(0, GROUND_Y, -20), 0), b = creature_spawn(S, THUG, v3(12, GROUND_Y, -22), 0);
    S->creatures[a].yaw = PI_F;
    S->creatures[b].yaw = 0;                    /* looks away, but is called */
    memset(seen, 0, sizeof seen);
    int covered = 0;
    for (int t = 0; t < 60 * 60; t++) { step(); covered += S->creatures[a].mode == CM_ALERT; }
    CHECK(seen[EV_CREATURE_ATTACK] > 10, "shoots, %d", seen[EV_CREATURE_ATTACK]);
    CHECK(covered > 60, "uses cover, %d ticks", covered);
    CHECK(gap(b) < 6, "the other one came to help, %g", (double)gap(b));
    /* a bullet that hits says what kind of creature fired it */
    creature_damage(S, (u32)b, 1e6f, DMG_BLUNT, v3(0, 0, 0), NOBODY);
    S->players[0].cheats.god = 0; S->players[0].life.health = 1e6f; S->players[0].harm = 0;
    for (int t = 0; t < 60 * 60 && !S->players[0].harm; t++) step();
    CHECK(S->players[0].harm == HARM_CREATURE && S->players[0].harm_what == GUNNER + 1, "shot by %d of kind %d", S->players[0].harm, S->players[0].harm_what);
    S->players[0].cheats.god = 1;
    /* Sneaking up from behind works, sprinting does not */
    for (int loud = 0; loud < 2; loud++) {
        stage();
        const int c = creature_spawn(S, THUG, v3(0, GROUND_Y, -9), 0);
        S->creatures[c].yaw = S->creatures[c].target_yaw = 0;
        S->creatures[c].timer = 100;
        S->players[0].crouching = !loud;
        S->players[0].body.vel = v3(0, 0, loud ? -6.5f : -1);
        int noticed = 0;
        for (int t = 0; t < 120; t++) { step(); noticed |= S->creatures[c].mode > CM_WANDER; }
        CHECK(noticed == loud, "loud %d noticed %d", loud, noticed);
        S->players[0].crouching = 0;
    }
    /* A shot draws them */
    stage();
    const int c = creature_spawn(S, THUG, v3(0, GROUND_Y, -60), 0);
    S->creatures[c].yaw = 0;
    noise_at(S, v3(0, GROUND_Y, 0), 100);
    CHECK(S->creatures[c].mode == CM_SEARCH, "searches");
    for (int t = 0; t < 60 * 15; t++) step();
    CHECK(gap(c) < 45, "comes to look, %g", (double)gap(c));
}

static void test_drones(void) {
    stage();
    S->players[0].cheats.god = 1;
    const int a = creature_spawn(S, SCOUT, v3(0, GROUND_Y + 6, -25), 0);
    S->creatures[a].yaw = PI_F;
    memset(seen, 0, sizeof seen);
    for (int t = 0; t < 60 * 60; t++) step();
    int assault = 0;
    for (int i = 0; i < MAX_CREATURES; i++) assault += S->creatures[i].used && S->creatures[i].def == ASSAULT;
    CHECK(assault > 0, "the scout calls others");
    CHECK(seen[EV_CREATURE_ATTACK] > 0, "they shoot");
    const float height = S->creatures[a].body.pos.y - GROUND_Y;
    CHECK(height > 3 && height < 12, "hovers at %g", (double)height);
}

static void test_spawning(void) {
    stage();
    S->players[0].life.dead = 0;
    S->players[0].cheats.god = 1;
    static u8 before[MAX_CREATURES];
    memset(before, 0, sizeof before);
    int most = 0, born = 0;
    for (int t = 0; t < 60 * 60 * 6; t++) {
        const vec3 from = S->players[0].body.pos;
        step();
        for (int i = 0; i < MAX_CREATURES; i++) {
            const creature *c = &S->creatures[i];
            if (c->used && !before[i]) {
                const float d = v3_dist(c->body.pos, from);
                born++;
                CHECK(d > 30 && d < 160, "spawned %g away", (double)d);
                const vec3 to = v3_norm(v3_sub(c->body.pos, from));
                CHECK(v3_dot(to, look_dir(S->players[0].yaw, 0)) < 0.45f || d > 60, "spawned in view");
            }
            before[i] = c->used;
        }
        most = maxi(most, live());
        S->players[0].yaw += 0.001f;
    }
    CHECK(born > 5 && most <= 50, "born %d, most %d", born, most);
    S->players[0].body.pos = v3(900, GROUND_Y, 900);
    for (int t = 0; t < 130; t++) step();
    for (int i = 0; i < MAX_CREATURES; i++) CHECK(!S->creatures[i].used || gap(i) < 215, "left behind");
    /* Camps are held */
    stage();
    S->layout->pois[0] = (poi){ .kind = POI_START, .pos = v3(0, GROUND_Y, 0) };
    S->layout->pois[1] = (poi){ .kind = POI_CAMP, .radius = 20, .pos = v3(0, GROUND_Y, 110) };
    S->layout->poi_count = 2;
    S->tick = 0;
    int guards = 0;
    for (int t = 0; t < 60 * 60; t++) step();
    for (int i = 0; i < MAX_CREATURES; i++) guards += S->creatures[i].used && C->creatures[S->creatures[i].def].mind == MIND_HUMAN && v3_dist(S->creatures[i].home, v3(0, GROUND_Y, 110)) < 25;
    CHECK(guards >= 2, "%d guards", guards);
}

static float base_hp(void) { float hp = 0; for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used) hp += S->pieces[i].hp; return hp; }

static void test_raids(void) {
    /* Nobody at home defends: ends at the time limit with damage done */
    stage();
    S->players[0].cheats.god = 1;
    house(0, 0);
    const u32 alarm = place(P_ALARM, -2, 2, 0);
    const float before = base_hp();
    memset(seen, 0, sizeof seen);
    raid_start(S, 0, 40);
    CHECK(S->bases[0].raid == 1 && S->bases[0].timer > 60, "the alarm warns early");
    int peak = 0, t = 0;
    /* A target that is broken is nobody's any more: the next piece built gets its number, and a loaded game would not know it */
    int ghosts = 0, broken = 0;
    for (; t < 60 * 700 && S->bases[0].raid; t++) {
        step();
        peak = maxi(peak, live());
        for (int i = 0; i < S->event_count; i++) broken += S->events[i].kind == EV_PIECE_REMOVED || S->events[i].kind == EV_PIECE_COLLAPSED;
        for (int i = 0; i < MAX_CREATURES; i++) { const creature *const c = &S->creatures[i]; ghosts += c->used && c->target_piece != NONE32 && !S->pieces[c->target_piece].used; }
    }
    CHECK(broken && !ghosts, "%d pieces broken; %d times a raider went for one that is gone", broken, ghosts);
    CHECK(!S->bases[0].raid, "the raid ends");
    CHECK(seen[EV_RAID_START] == 1 && seen[EV_RAID_END] == 1, "events %d %d", seen[EV_RAID_START], seen[EV_RAID_END]);
    CHECK(peak >= 3, "%d raiders", peak);
    CHECK(base_hp() < before * 0.9f, "base %g -> %g", (double)before, (double)base_hp());
    printf("  undefended raid: %.0f s, %d creatures at once, base %.0f -> %.0f, %d attacks\n", t / 60.0, peak, (double)before, (double)base_hp(), seen[EV_CREATURE_ATTACK]);
    (void)alarm;
    /* Raiders that die end it early */
    stage();
    S->players[0].cheats.god = 1;
    house(0, 0);
    raid_start(S, 0, 20);
    for (t = 0; t < 60 * 700 && S->bases[0].raid; t++) {
        step();
        if (t % 60 == 0) for (u32 i = 0; i < MAX_CREATURES; i++) if (S->creatures[i].used && S->creatures[i].raid) creature_damage(S, i, 30, DMG_BULLET, S->players[0].body.pos, 0);
    }
    CHECK(!S->bases[0].raid && t < 60 * 250, "beaten after %d s", t / 60);
    /* Heat builds up by itself, but never strikes in the first two days */
    stage();
    S->players[0].cheats.god = 1;
    for (int k = 0; k < 40; k++) place(P_WALL, 30 + 3 * (float)(k % 10), 30 + 3 * (float)(k / 10), 0);
    S->bases[0].heat = 140;
    S->time = at(1.9);
    while (S->time < at(1.999)) { step(); if (S->bases[0].raid) break; }
    CHECK(!S->bases[0].raid, "raid on day 1");
    S->time = at(2.01);
    for (t = 0; t < 60 * 60 && !S->bases[0].raid; t++) step();
    CHECK(S->bases[0].raid, "no raid on day 2");
}

static u64 play(void) {
    stage();
    S->tick = 0;
    S->time = at(0.9);
    S->players[0].cheats.god = 1;
    house(0, 0);
    for (int i = 0; i < 14; i++) creature_spawn(S, i % C_COUNT, v3(-30 + 5 * (float)i, GROUND_Y + (i % C_COUNT >= SCOUT ? 5 : 0), -30), 0);
    raid_start(S, 0, 30);
    u64 h = 0;
    for (int t = 0; t < 60 * 90; t++) { step(); if (t % 60 == 0) h = h * 31 + sim_hash(S); }
    return h;
}

static void measure(void) {
    stage();
    S->players[0].cheats.god = 1;
    S->time = at(0.5);
    house(0, 0);
    for (int i = 0; i < 60; i++) {
        const float a = (float)i * 0.6f, r = 14 + 0.4f * (float)i;
        const int def = i % C_COUNT, c = creature_spawn(S, def, v3(r * cosf(a), GROUND_Y + (def >= SCOUT ? 5 : 0), r * sinf(a)), i % 3 == 0 && C->creatures[def].raid_cost > 0);
        S->creatures[c].hp = 1e6f;
    }
    const int ticks = 3000;
    struct timespec a, b;
    double worst = 0, sum = 0;
    for (int t = 0; t < ticks; t++) {
        clock_gettime(CLOCK_MONOTONIC, &a);
        S->event_count = 0;
        creatures_tick(S);
        clock_gettime(CLOCK_MONOTONIC, &b);
        const double ms = (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) * 1e-6;
        sum += ms;
        if (ms > worst) worst = ms;
        combat_tick(S); weapon_tick(S, 0, &IN);
        S->tick++;
    }
    int busy = 0;
    for (int i = 0; i < MAX_CREATURES; i++) busy += S->creatures[i].used && S->creatures[i].mode > CM_WANDER;
    printf("  %d active creatures, %d of them after something: %.3f ms per tick, worst %.3f ms\n", live(), busy, sum / ticks, worst);
#if !defined(__SANITIZE_ADDRESS__)
    CHECK(sum / ticks < 1, "too slow");
#endif
}

int main(void) {
    make_content();
    stage_new();
    test_around_walls();
    test_prey();
    test_predators();
    test_territorial();
    test_humans();
    test_drones();
    test_spawning();
    test_raids();
    const u64 a = play(), b = play();
    CHECK(a == b, "same start, different result");
    measure();
    sim_destroy(S);
    free(C);
    printf(failures ? "creatures: %d failures\n" : "creatures: ok\n", failures);
    return failures != 0;
}
