/* Weapons, projectiles, explosions, turrets and shields, on hand-made content and a flat world. */
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>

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

enum { AMMO, CELL, FUEL, SPEAR, GRENADE, MOLOTOV, MINE, LASER, PLASMA, CROSSBOW, SHOTGUN, FLAMER, ROCKET, PLAIN, GRID };
enum { KINDS = 5 };                      /* melee bow gun beam throw */
enum { C_SOFT, C_HARD, C_DEER, C_COUNT };
enum { P_WALL, P_HARD, P_TURRET, P_LASER, P_SHIELD, P_SPIKES, P_COUNT };

static const box wall_box = { { 0, 1.45f, 0 }, { 1.5f, 1.45f, 0.1f } }, small_box = { { 0, 0.95f, 0 }, { 0.4f, 0.95f, 0.4f } };
static content *C;

static int grid_item(int kind, int type) { return GRID + (kind - 1) * DMG_COUNT + type; }

static item_def *item(int i, const char *id, item_kind kind) {
    item_def *d = &C->items[i];
    snprintf(d->id, sizeof d->id, "%s", id);
    snprintf(d->name, sizeof d->name, "%s", id);
    d->kind = (u8)kind;
    d->wear = d->part = d->material = 0xff;
    d->model = d->ammo = d->teaches = NONE16;
    d->damage_type = DMG_BLUNT;
    d->stack_max = 100;
    for (int k = 0; k < STAT_COUNT; k++) d->scale.v[k] = 1;
    for (int k = 0; k < 4; k++) d->salvage[k].item = NONE16;
    C->item_count = maxi(C->item_count, i + 1);
    return d;
}

static item_def *weapon(int i, const char *id, attack_kind attack, damage_type type, float damage, float rate) {
    item_def *d = item(i, id, ITEM_WEAPON);
    d->attack = (u8)attack;
    d->damage_type = (u8)type;
    d->stack_max = attack == ATTACK_THROW ? 10 : 1;
    d->stats.v[STAT_damage] = damage;
    d->stats.v[STAT_rate] = rate;
    d->stats.v[STAT_durability] = 200;
    d->stats.v[STAT_range] = 100;
    return d;
}
#define SET(d, stat, value) (d)->stats.v[STAT_##stat] = (value)

static void make_content(void) {
    C = calloc(1, sizeof *C);
    item(AMMO, "round", ITEM_AMMO);
    item(PLAIN, "plank", ITEM_MATERIAL);
    item_def *d = item(CELL, "cell", ITEM_PART);
    d->part = PART_CELL;
    SET(d, magazine, 60);
    item(FUEL, "fuel", ITEM_AMMO);
    d = weapon(SPEAR, "spear", ATTACK_MELEE, DMG_PIERCE, 20, 1); SET(d, reach, 2.8f);
    d = weapon(GRENADE, "grenade", ATTACK_THROW, DMG_EXPLOSIVE, 100, 1); SET(d, blast, 5); SET(d, velocity, 15);
    d = weapon(MOLOTOV, "molotov", ATTACK_THROW, DMG_FIRE, 40, 1); SET(d, blast, 3); SET(d, velocity, 15);
    d = weapon(MINE, "mine", ATTACK_THROW, DMG_EXPLOSIVE, 100, 1); SET(d, blast, 4); SET(d, velocity, 3);
    d = weapon(LASER, "laser", ATTACK_BEAM, DMG_ENERGY, 30, 5); SET(d, energy_use, 3); SET(d, magazine, 60); SET(d, reload, 1);
    d = weapon(PLASMA, "plasma", ATTACK_GUN, DMG_ENERGY, 40, 4); SET(d, energy_use, 6); SET(d, magazine, 60); SET(d, velocity, 90); SET(d, blast, 1.2f);
    d = weapon(CROSSBOW, "crossbow", ATTACK_BOW, DMG_PIERCE, 50, 0.5f); d->ammo = AMMO; SET(d, magazine, 1); SET(d, reload, 1); SET(d, velocity, 65);
    d = weapon(SHOTGUN, "shotgun", ATTACK_GUN, DMG_BULLET, 9, 1); d->ammo = AMMO; SET(d, magazine, 2); SET(d, reload, 1); SET(d, pellets, 8); SET(d, spread, 4); SET(d, velocity, 300); SET(d, recoil, 6);
    d = weapon(FLAMER, "flamer", ATTACK_GUN, DMG_FIRE, 9, 12); d->ammo = FUEL; SET(d, magazine, 60); SET(d, reload, 1); SET(d, velocity, 18); SET(d, range, 14);
    d = weapon(ROCKET, "launcher", ATTACK_GUN, DMG_EXPLOSIVE, 160, 0.5f); d->ammo = AMMO; SET(d, magazine, 1); SET(d, reload, 1); SET(d, velocity, 55); SET(d, blast, 5);
    for (int k = ATTACK_MELEE; k <= ATTACK_THROW; k++)
        for (int t = 0; t < DMG_COUNT; t++) {
            d = weapon(grid_item(k, t), "grid", (attack_kind)k, (damage_type)t, 20, 2);
            if (k == ATTACK_MELEE) { SET(d, reach, 2); SET(d, mine, 2); }
            if (k == ATTACK_BOW) { d->ammo = AMMO; SET(d, velocity, 50); }
            if (k == ATTACK_GUN) { d->ammo = AMMO; SET(d, magazine, 10); SET(d, reload, 0.5f); SET(d, velocity, 300); if (t == DMG_EXPLOSIVE) SET(d, blast, 3); }
            if (k == ATTACK_BEAM) { SET(d, energy_use, 1); SET(d, magazine, 60); }
            if (k == ATTACK_THROW) { SET(d, velocity, 18); if (t == DMG_EXPLOSIVE || t == DMG_FIRE) { SET(d, blast, 3); SET(d, velocity, 9); } }
        }

    static const char *names[] = { "soft", "hard", "deer" };
    for (int i = 0; i < C_COUNT; i++) {
        creature_def *c = &C->creatures[i];
        *c = (creature_def){ .mind = i == C_DEER ? MIND_PREY : MIND_HUMAN, .attack = ATTACK_MELEE, .loot = i == C_SOFT ? 0 : NONE16, .hp = 500, .speed = 2, .run_speed = 5, .damage = 10,
                             .attack_rate = 1, .attack_range = 1.5f, .sight = 40, .hearing = 30, .radius = 0.4f, .height = 1.8f, .scale = 1, .group = 1, .night_factor = 1 };
        snprintf(c->id, sizeof c->id, "%s", names[i]);
        if (i == C_HARD) for (int t = 0; t < DMG_COUNT; t++) c->resist[t] = 0.5f;
    }
    C->creature_count = C_COUNT;
    C->loot[0] = (loot_def){ .rolls_min = 2, .rolls_max = 3, .entry_count = 1, .entries = { { PLAIN, 1, 4, 1 } } };
    C->loot_count = 1;

    C->boxes[0] = wall_box;
    C->boxes[1] = small_box;
    C->box_count = 2;
    C->models[0] = (model_def){ .id = "wall", .box_first = 0, .box_count = 1, .radius = 2, .height = 3 };
    C->models[1] = (model_def){ .id = "prop", .box_first = 1, .box_count = 1, .radius = 1, .height = 1.2f };
    C->model_count = 2;
    for (int i = 0; i < P_COUNT; i++) {
        piece_def *p = &C->pieces[i];
        *p = (piece_def){ .shape = i <= P_HARD ? SHAPE_WALL : SHAPE_PROP, .hp = 1000, .model = i <= P_HARD ? 0 : 1, .research = NONE16, .upgrade_to = NONE16, .strength = 10, .load = 1 };
        snprintf(p->id, sizeof p->id, "piece%d", i);
        if (i == P_HARD) for (int t = 0; t < DMG_COUNT; t++) p->resist[t] = 0.5f;
    }
    C->pieces[P_TURRET].device = C->pieces[P_LASER].device = DEVICE_TURRET;
    C->pieces[P_TURRET].slots = 4;
    C->pieces[P_TURRET].range = C->pieces[P_LASER].range = 30;
    C->pieces[P_TURRET].power = C->pieces[P_LASER].power = -50;
    C->pieces[P_SHIELD].device = DEVICE_SHIELD;
    C->pieces[P_SHIELD].range = 10;
    C->pieces[P_SPIKES].category = 5;
    snprintf(C->pieces[P_SPIKES].id, sizeof C->pieces[P_SPIKES].id, "spike_trap");
    C->piece_count = P_COUNT;
    C->nodes[0] = (node_def){ .tool = TOOL_MINE, .model = 1, .stump_model = NONE16, .hp = 50, .min_scale = 1, .max_scale = 1 };
    for (int k = 0; k < 4; k++) C->nodes[0].yield[k].item = NONE16;
    for (int k = 0; k < 3; k++) C->nodes[0].finish[k].item = NONE16;
    C->nodes[0].yield[0] = (amount){ PLAIN, 1 };
    C->node_count = 1;
}

/* --- a small stage: the player at the origin looks down -z --- */

static sim *S;
static sim_input IN;
#define GROUND_Y 10.0f

static void stage_new(void) {
    terrain *t = calloc(1, sizeof *t);
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = GROUND_Y; t->splat[i] = 0xf00; t->biome[i] = BIOME_FOREST; }
    S = sim_create_on(C, 7, t);
    /* Whatever the generator placed would only be in the way */
    S->layout->prop_count = S->layout->node_count = S->layout->poi_count = S->layout->loot_count = 0;
    S->layout->nodes[0] = (node_spawn){ .type = 0, .pos = v3(40, GROUND_Y, 0), .scale = 1 };
    S->layout->node_count = 1;
}

static void stage(void) {
    phys_destroy(S->phys);
    S->phys = phys_create(S->ground);
    memset(S->creatures, 0, sizeof S->creatures);
    memset(S->projectiles, 0, sizeof S->projectiles);
    memset(S->pieces, 0, sizeof S->pieces);
    memset(S->devices, 0, sizeof S->devices);
    memset(S->containers, 0, sizeof S->containers);
    for (int i = 0; i < MAX_PIECES; i++) S->pieces[i].def = S->pieces[i].device = NONE16;
    for (int i = 0; i < MAX_DROPS; i++) S->drops[i] = (drop){ .stack = EMPTY_STACK };
    for (int i = 0; i < MAX_CREATURES; i++) S->creatures[i].body_id = PHYS_NONE;
    S->piece_top = S->device_top = S->container_top = S->creature_top = S->drop_top = S->projectile_top = 0;
    S->bases[0].raid = 0;
    S->bases[0].heat = 0;
    S->nodes[0] = (node_state){ .hp = 50, .body = PHYS_NONE };
    player *p = &S->players[0];
    p->body = (capsule_state){ .pos = v3(0, GROUND_Y, 0), .grounded = 1, .ground_body = PHYS_NONE };
    p->yaw = p->pitch = p->swing = p->reload = p->draw = p->recoil_pitch = p->recoil_yaw = 0;
    p->life = (survival){ .health = 100, .stamina = 100, .food = 100, .water = 100, .body_temp = 37 };
    memset(p->skill, 0, sizeof p->skill);
    p->hotbar = 0;
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    IN = (sim_input){ 0 };
    S->event_count = 0;
}

static void hold(int it, int count, int charge) {
    S->players[0].bag[0] = stack_make(C, it, count, 43);     /* the quality that leaves the numbers as they are */
    S->players[0].bag[0].charge = (u16)charge;
}
static u32 wall(int def, float z) {
    const u32 i = (u32)S->piece_top++;
    const piece_def *d = &C->pieces[def];
    S->pieces[i] = (piece){ .def = (u16)def, .used = 1, .on = 1, .device = NONE16, .pos = v3(0, GROUND_Y, z), .hp = d->hp, .stability = 1 };
    const model_def *m = &C->models[d->model];
    S->pieces[i].body = phys_add(S->phys, BODY_PIECE, i, S->pieces[i].pos, 0, 1, &C->boxes[m->box_first], m->box_count);
    if (d->device != DEVICE_NONE) {
        S->pieces[i].device = (u16)S->device_top;
        S->devices[S->device_top++] = (device){ .used = 1, .kind = d->device, .piece = i, .container = NONE16, .satisfied = 1, .target = NONE32 };
    }
    return i;
}
static int events(event_kind k) { int n = 0; for (int i = 0; i < S->event_count; i++) n += S->events[i].kind == k; return n; }
/* Runs the combat module only, events add up */
static void run(int ticks) { for (int i = 0; i < ticks; i++) { combat_tick(S); weapon_tick(S, 0, &IN); S->tick++; } }
static void use(int hold_ticks, int after) { IN.attack = 1; run(hold_ticks); IN.attack = 0; run(after); }

/* --- tests --- */

static void test_grid(void) {
    static const char *kinds[] = { "", "melee", "bow", "gun", "beam", "throw" };
    for (int k = ATTACK_MELEE; k <= ATTACK_THROW; k++)
        for (int t = 0; t < DMG_COUNT; t++) {
            const float z = k == ATTACK_MELEE ? -1.6f : -6;
            float lost[2];
            for (int hard = 0; hard < 2; hard++) {
                stage();
                hold(grid_item(k, t), k == ATTACK_THROW ? 5 : 1, 10);
                S->players[0].bag[9] = stack_make(C, AMMO, 20, 50);
                const int c = creature_spawn(S, hard ? C_HARD : C_SOFT, v3(0, GROUND_Y, z), 0);
                use(70, 200);
                lost[hard] = 500 - S->creatures[c].hp;
                CHECK(lost[hard] > 0, "%s %s did nothing to a creature", kinds[k], damage_names[t]);
                CHECK(events(EV_HIT_CREATURE) > 0, "%s %s", kinds[k], damage_names[t]);
            }
            CHECK(lost[1] < lost[0] * 0.95f, "%s %s ignores resistance: %g %g", kinds[k], damage_names[t], (double)lost[0], (double)lost[1]);
            for (int hard = 0; hard < 2; hard++) {
                stage();
                hold(grid_item(k, t), k == ATTACK_THROW ? 5 : 1, 10);
                S->players[0].bag[9] = stack_make(C, AMMO, 20, 50);
                const u32 w = wall(hard ? P_HARD : P_WALL, z);
                use(70, 200);
                lost[hard] = 1000 - S->pieces[w].hp;
                CHECK(lost[hard] > 0, "%s %s did nothing to a wall", kinds[k], damage_names[t]);
            }
            CHECK(lost[1] < lost[0] * 0.95f, "%s %s ignores resistance of walls: %g %g", kinds[k], damage_names[t], (double)lost[0], (double)lost[1]);
            stage();
            hold(grid_item(k, t), k == ATTACK_THROW ? 5 : 1, 10);
            S->players[0].bag[9] = stack_make(C, AMMO, 20, 50);
            S->layout->nodes[0].pos = v3(0, GROUND_Y, z);
            node_add_body(S, 0);
            use(70, 200);
            if (k == ATTACK_THROW && t == DMG_FIRE) continue;   /* flames do not mine */
            CHECK(S->nodes[0].hp < 50 || S->nodes[0].gone, "%s %s did nothing to a node", kinds[k], damage_names[t]);
        }
}

static void test_hands_and_wear(void) {
    stage();
    const int c = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -1.2f), 0);
    use(60, 30);
    CHECK(S->creatures[c].hp < 500, "fists");
    CHECK(S->players[0].life.stamina < 100, "swings tire");
    stage();
    creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -1.2f), 0);
    hold(grid_item(ATTACK_MELEE, DMG_SLASH), 1, 0);
    S->players[0].bag[0].durability = 2;
    use(180, 0);
    CHECK(stack_empty(&S->players[0].bag[0]) && events(EV_ITEM_BROKE) == 1, "the weapon breaks after two hits");
    /* Misses and creatures behind */
    stage();
    const int back = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, 1.2f), 0), away = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -5), 0);
    hold(grid_item(ATTACK_MELEE, DMG_SLASH), 1, 0);
    use(120, 0);
    CHECK(S->creatures[back].hp == 500 && S->creatures[away].hp == 500, "out of the arc");
    CHECK(S->players[0].bag[0].durability == 200, "a miss costs nothing");
}

static void test_ammo(void) {
    stage();
    hold(grid_item(ATTACK_GUN, DMG_BULLET), 1, 3);
    S->players[0].bag[5] = stack_make(C, AMMO, 7, 50);
    IN.attack = 1;
    run(1); CHECK(S->players[0].bag[0].charge == 2 && events(EV_SHOT) == 1, "one round per shot");
    run(95); /* empties the magazine, then reloads by itself */
    CHECK(S->players[0].reload > 0 && events(EV_RELOAD) == 1, "reload %g charge %d", (double)S->players[0].reload, S->players[0].bag[0].charge);
    IN.attack = 0;
    run(40);
    CHECK(S->players[0].bag[0].charge == 7 && slots_count(S->players[0].bag, BAG_SLOTS, AMMO) == 0, "charge %d", S->players[0].bag[0].charge);
    IN.attack = 1; run(400);
    CHECK(S->players[0].bag[0].charge == 0 && events(EV_DRY_FIRE) > 0, "dry fire");
    CHECK(events(EV_SHOT) == 10, "ten rounds, %d shots", events(EV_SHOT));

    stage();
    hold(grid_item(ATTACK_BOW, DMG_PIERCE), 1, 0);
    S->players[0].bag[5] = stack_make(C, AMMO, 2, 50);
    IN.attack = 1; run(20);
    CHECK(S->players[0].draw > 0.4f && events(EV_SHOT) == 0, "drawing");
    IN.attack = 0; run(1);
    CHECK(events(EV_SHOT) == 1 && slots_count(S->players[0].bag, BAG_SLOTS, AMMO) == 1, "releasing shoots");
    run(60);
    IN.attack = 1; run(3); IN.attack = 0; run(1);
    CHECK(events(EV_SHOT) == 1 && slots_count(S->players[0].bag, BAG_SLOTS, AMMO) == 1, "a twitch keeps the arrow");

    stage();
    hold(CROSSBOW, 1, 0);
    S->players[0].bag[5] = stack_make(C, AMMO, 2, 50);
    combat_command(S, 0, &(sim_cmd){ .kind = CMD_RELOAD });
    run(70);
    CHECK(S->players[0].bag[0].charge == 1 && slots_count(S->players[0].bag, BAG_SLOTS, AMMO) == 1, "crossbow loaded");
    use(1, 0);
    CHECK(S->players[0].bag[0].charge == 0 && events(EV_SHOT) == 1, "crossbow shot");

    stage();
    hold(LASER, 1, 7);
    S->players[0].bag[5] = stack_make(C, CELL, 2, 100);
    use(26, 0);
    CHECK(events(EV_BEAM) == 2 && S->players[0].bag[0].charge == 1, "two pulses of three, %d beams, charge %d", events(EV_BEAM), S->players[0].bag[0].charge);
    combat_command(S, 0, &(sim_cmd){ .kind = CMD_RELOAD });
    run(90);
    CHECK(S->players[0].bag[0].charge == 60 && slots_count(S->players[0].bag, BAG_SLOTS, CELL) == 1, "one cell fills it, charge %d", S->players[0].bag[0].charge);

    stage();
    hold(FLAMER, 1, 0);
    S->players[0].bag[5] = stack_make(C, FUEL, 2, 100);
    combat_command(S, 0, &(sim_cmd){ .kind = CMD_RELOAD });
    run(70);
    CHECK(S->players[0].bag[0].charge == 2 && slots_count(S->players[0].bag, BAG_SLOTS, FUEL) == 0, "fuel counts like rounds");
}

static void test_heat_and_recoil(void) {
    stage();
    hold(LASER, 1, 60);
    IN.attack = 1;
    int ticks = 0;
    while (S->players[0].draw > -1 && ticks < 600 && S->players[0].bag[0].charge >= 3) { run(1); ticks++; }
    CHECK(S->players[0].draw <= -0.9f || S->players[0].bag[0].charge < 3, "the beam overheats");
    stage();
    hold(SHOTGUN, 1, 2);
    use(1, 0);
    CHECK(S->players[0].recoil_pitch > 0.05f, "recoil %g", (double)S->players[0].recoil_pitch);
    int pellets = 0;
    for (int i = 0; i < MAX_PROJECTILES; i++) pellets += S->projectiles[i].used;
    CHECK(pellets == 8, "%d pellets", pellets);
    run(120);
    CHECK(fabsf(S->players[0].recoil_pitch) < 0.001f, "recoil settles");
}

/* Mean angle off the line of sight */
static float mean_spread(float speed, int aim, int crouch) {
    float sum = 0;
    int n = 0;
    for (int k = 0; k < 40; k++) {
        stage();
        hold(SHOTGUN, 1, 2);
        S->players[0].body.vel = v3(speed, 0, 0);
        S->players[0].crouching = (u8)crouch;
        IN.aim = (u8)aim;
        use(1, 0);
        for (int i = 0; i < MAX_PROJECTILES; i++)
            if (S->projectiles[i].used) { sum += acosf(clampf(-v3_norm(S->projectiles[i].vel).z, -1, 1)); n++; }
    }
    S->players[0].crouching = 0;
    return sum / (float)n;
}
static void test_spread(void) {
    const float still = mean_spread(0, 0, 0), run_ = mean_spread(6, 0, 0), aim = mean_spread(0, 1, 0), low = mean_spread(0, 0, 1);
    CHECK(run_ > still * 1.5f, "%g %g", (double)run_, (double)still);
    CHECK(aim < still * 0.6f, "%g %g", (double)aim, (double)still);
    CHECK(low < still * 0.95f, "%g %g", (double)low, (double)still);
}

static void test_tunnelling(void) {
    for (float speed = 100; speed <= 2400; speed += 137) {
        stage();
        const u32 w = wall(P_WALL, -10);
        const int behind = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -12), 0);
        const projectile p = { .from_player = 1, .damage_type = DMG_BULLET, .kind = PROJ_BULLET, .pos = v3(0, GROUND_Y + 1.5f, 0), .vel = v3(0, 0, -speed), .damage = 10, .penetration = 0.95f, .life = 2, .thrown = EMPTY_STACK };
        projectile_launch(S, &p);
        run(30);
        CHECK(S->pieces[w].hp < 1000 && S->creatures[behind].hp == 500, "went through the wall at %g m/s", (double)speed);
        stage();
        const int a = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -10), 0), b = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -13), 0);
        projectile_launch(S, &p);
        run(30);
        CHECK(S->creatures[a].hp < 500 && S->creatures[b].hp < 500 && S->creatures[b].hp > S->creatures[a].hp, "piercing shot at %g m/s: %g %g", (double)speed, (double)S->creatures[a].hp, (double)S->creatures[b].hp);
        stage();
        const int only = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -10), 0), next = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -13), 0);
        projectile weak = p;
        weak.penetration = 0;
        projectile_launch(S, &weak);
        run(30);
        CHECK(S->creatures[only].hp < 500 && S->creatures[next].hp == 500, "a plain bullet stops in the first body");
    }
    /* Penetration beats resistance */
    float lost[2];
    for (int k = 0; k < 2; k++) {
        stage();
        const int c = creature_spawn(S, C_HARD, v3(0, GROUND_Y, -5), 0);
        projectile_launch(S, &(projectile){ .from_player = 1, .damage_type = DMG_BULLET, .kind = PROJ_BULLET, .pos = v3(0, GROUND_Y + 1, 0), .vel = v3(0, 0, -200), .damage = 50, .penetration = k ? 1.0f : 0, .life = 1, .thrown = EMPTY_STACK });
        run(10);
        lost[k] = 500 - S->creatures[c].hp;
    }
    CHECK(fabsf(lost[0] - 25) < 0.1f && fabsf(lost[1] - 50) < 1, "%g %g", (double)lost[0], (double)lost[1]);
    /* Creatures do not shoot each other, but do hit the player */
    stage();
    const int friend = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -5), 0);
    projectile_launch(S, &(projectile){ .damage_type = DMG_BULLET, .kind = PROJ_BULLET, .pos = v3(0, GROUND_Y + 1, -10), .vel = v3(0, 0, 200), .damage = 10, .life = 1, .thrown = EMPTY_STACK });
    run(10);
    CHECK(S->creatures[friend].hp == 500 && S->players[0].life.health < 100, "health %g", (double)S->players[0].life.health);
}

static void test_explosion(void) {
    stage();
    const int near = creature_spawn(S, C_SOFT, v3(-2, GROUND_Y, -10), 0), far = creature_spawn(S, C_SOFT, v3(-4.5f, GROUND_Y, -10), 0), out = creature_spawn(S, C_SOFT, v3(-9, GROUND_Y, -10), 0);
    const int hidden = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -12), 0);
    const u32 w = wall(P_WALL, -11);
    explosion(S, v3(0, GROUND_Y + 0.5f, -10), 6, 100, 0);
    const creature *c = S->creatures;
    CHECK(c[near].hp < c[far].hp && c[far].hp < 500 && c[out].hp == 500, "falloff %g %g %g", (double)c[near].hp, (double)c[far].hp, (double)c[out].hp);
    CHECK(c[hidden].hp == 500, "the wall gives cover");
    CHECK(S->pieces[w].hp < 1000, "the wall is hurt");
    CHECK(S->players[0].life.health == 100, "out of range");
    stage();
    explosion(S, v3(0, GROUND_Y + 0.5f, -2), 6, 50, 0);
    CHECK(S->players[0].life.health < 100, "own explosives hurt");

    stage();
    const int g = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -10), 0);
    hold(GRENADE, 2, 0);
    S->players[0].pitch = -0.15f;
    use(1, 60);
    CHECK(S->players[0].bag[0].count == 1 && events(EV_EXPLOSION) == 0, "fuse");
    run(120);
    CHECK(events(EV_EXPLOSION) == 1 && S->creatures[g].hp < 500, "grenade");

    stage();
    hold(MINE, 1, 0);
    S->players[0].pitch = -0.5f;
    use(1, 120);
    CHECK(stack_empty(&S->players[0].bag[0]) && events(EV_EXPLOSION) == 0, "mine placed");
    const int m = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -1.5f), 0);
    run(2);
    CHECK(events(EV_EXPLOSION) == 1 && S->creatures[m].hp < 500, "mine goes off");
}

static void test_recovery(void) {
    stage();
    hold(SPEAR, 1, 0);
    S->players[0].bag[0].quality = 77;
    S->players[0].bag[0].durability = 90;
    wall(P_WALL, -8);
    IN.aim = 1;
    use(50, 60);
    int found = 0;
    for (int i = 0; i < MAX_DROPS; i++)
        found += S->drops[i].used && S->drops[i].stack.item == SPEAR && S->drops[i].stack.quality == 77 && S->drops[i].stack.durability == 88;
    CHECK(stack_empty(&S->players[0].bag[0]) && found == 1, "the spear lies there, a little worn");
    int arrows = 0;
    stage();
    hold(grid_item(ATTACK_BOW, DMG_PIERCE), 1, 0);
    S->players[0].bag[5] = stack_make(C, AMMO, 40, 50);
    wall(P_WALL, -8);
    for (int k = 0; k < 40; k++) use(50, 40);
    for (int i = 0; i < MAX_DROPS; i++) if (S->drops[i].used) arrows += S->drops[i].stack.count;
    CHECK(arrows > 10 && arrows < 40, "%d of 40 arrows back", arrows);
}

static void test_death(void) {
    stage();
    const int c = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -5), 0);
    const u32 kills = S->players[0].stats.kills;
    creature_damage(S, (u32)c, 10000, DMG_BULLET, S->players[0].body.pos, 0);
    CHECK(S->creatures[c].mode == CM_DEAD && events(EV_CREATURE_DIED) == 1 && S->players[0].stats.kills == kills + 1, "dead");
    int box_ = -1;
    for (int i = 0; i < S->container_top; i++) if (S->containers[i].used && S->containers[i].kind == 2 && S->containers[i].owner == (u32)c) box_ = i;
    CHECK(box_ >= 0 && slots_count(S->containers[box_].slot, 32, PLAIN) >= 2, "a corpse with loot");
    creature_damage(S, (u32)c, 10, DMG_BULLET, S->players[0].body.pos, 0);
    CHECK(events(EV_CREATURE_DIED) == 1, "only dies once");
    S->cheats.no_ai = 1;
    for (int i = 0; i < 60 * 330; i++) { creatures_tick(S); S->tick++; }
    S->cheats.no_ai = 0;
    CHECK(!S->creatures[c].used && (box_ < 0 || !S->containers[box_].used), "the corpse is gone after a while");
}

static void test_defences(void) {
    for (int k = 0; k < 2; k++) {
        stage();
        const u32 t = wall(k ? P_LASER : P_TURRET, 5);
        const int foe = creature_spawn(S, C_SOFT, v3(3, GROUND_Y, -10), 0), deer = creature_spawn(S, C_DEER, v3(-2, GROUND_Y, 0), 0);
        if (!k) {
            S->devices[0].container = 0;
            S->containers[0] = (container){ .used = 1, .slots = 4, .owner = t };
            for (int i = 0; i < CONTAINER_SLOTS; i++) S->containers[0].slot[i] = EMPTY_STACK;
            S->containers[0].slot[0] = stack_make(C, AMMO, 5, 50);
            S->container_top = 1;
        }
        S->devices[0].satisfied = 0;
        run(120);
        CHECK(S->creatures[foe].hp == 500, "no power, no shots");
        S->devices[0].satisfied = 1;
        run(600);
        CHECK(S->creatures[foe].hp < 500 && S->creatures[deer].hp == 500, "turret %d: foe %g deer %g", k, (double)S->creatures[foe].hp, (double)S->creatures[deer].hp);
        CHECK(S->pieces[t].hp == 1000, "does not hit itself");
        if (!k) CHECK(slots_count(S->containers[0].slot, 4, AMMO) == 0 && events(EV_SHOT) == 5, "five rounds");
        /* A wall in between */
        stage();
        wall(k ? P_LASER : P_TURRET, 5);
        S->devices[0].container = NONE16;
        wall(P_WALL, 0);
        const int safe = creature_spawn(S, C_SOFT, v3(0, GROUND_Y, -5), 0);
        run(300);
        CHECK(S->devices[0].target == NONE32 && S->creatures[safe].hp == 500, "no line of sight");
    }
    stage();
    const u32 w = wall(P_WALL, 0.9f), sh = wall(P_SHIELD, 6);
    (void)sh;
    const projectile shot = { .damage_type = DMG_BULLET, .kind = PROJ_BULLET, .pos = v3(1, GROUND_Y + 1.5f, -10), .vel = v3(0, 0, 200), .damage = 100, .life = 1, .thrown = EMPTY_STACK };
    for (int i = 0; i < 4; i++) { projectile_launch(S, &shot); run(10); }
    CHECK(S->pieces[w].hp == 1000, "the shield takes it");
    for (int i = 0; i < 4; i++) { projectile_launch(S, &shot); run(10); }
    CHECK(S->pieces[w].hp < 1000, "until it is overloaded");
    run(60 * 60);
    const float hp = S->pieces[w].hp;
    projectile_launch(S, &shot); run(10);
    CHECK(S->pieces[w].hp == hp, "and it recovers");
    S->devices[0].satisfied = 0;
    projectile_launch(S, &shot); run(10);
    CHECK(S->pieces[w].hp < hp, "not without power");
}

static void test_spikes(void) {
    stage();
    const u32 t = wall(P_SPIKES, -5);
    const int on = creature_spawn(S, C_SOFT, v3(0.6f, GROUND_Y, -5), 0), off = creature_spawn(S, C_SOFT, v3(4, GROUND_Y, -5), 0);
    run(100);
    CHECK(S->creatures[on].hp < 480 && S->creatures[off].hp == 500 && S->pieces[t].hp < 1000, "spikes %g", (double)S->creatures[on].hp);
}

/* Every weapon in data/ hurts a real creature, uses what it says it uses and fires again after reloading. */
static void test_real_weapons(void) {
    content *const made = C, *const real = calloc(1, sizeof *real);
    if (content_load(real, "common/data")) { printf("  data/ not loaded, skipped: %s\n", real->error); free(real); return; }
    C = real;
    S->c = real;
    int tried = 0;
    const int target = content_find_creature(C, "scavenger_heavy");
    for (int i = 0; i < C->item_count && target >= 0; i++) {
        const item_def *d = &C->items[i];
        if (d->attack == ATTACK_NONE) continue;
        stage();
        hold(i, d->stack_max > 1 ? 3 : 1, 0);
        item_stack *st = &S->players[0].bag[0];
        for (int slot = 0, n = 0; slot < PART_SLOT_COUNT; slot++) {
            if (d->slots[slot] != 2 || n == STACK_PARTS) continue;
            for (int k = 0; k < C->item_count; k++)
                if (C->items[k].kind == ITEM_PART && C->items[k].part == slot) { st->parts[n++] = (part_ref){ (u16)k, C->items[k].material, 50 }; break; }
        }
        item_stats w;
        stack_stats(C, st, &w);
        st->durability = (u16)w.v[STAT_durability];
        if (d->ammo != NONE16) S->players[0].bag[10] = stack_make(C, d->ammo, 100, 50);
        const int cell = content_find_item(C, "energy_cell");
        if (w.v[STAT_energy_use] > 0) S->players[0].bag[11] = stack_make(C, cell, 3, 50);
        combat_command(S, 0, &(sim_cmd){ .kind = CMD_RELOAD });
        run(60 * 6);
        const int mine = d->attack == ATTACK_THROW && w.v[STAT_velocity] < 5, melee = d->attack == ATTACK_MELEE;
        const float hp = C->creatures[target].hp;
        const vec3 at = v3(0, GROUND_Y, melee ? -1.4f : mine ? -2.5f : -6);
        if (d->attack == ATTACK_THROW) S->players[0].pitch = mine ? -0.6f : -0.2f;
        int c = mine ? -1 : creature_spawn(S, target, at, 0);
        for (int k = 0; k < 5; k++) { use(75, 5); if (mine && k == 4) { run(100); c = creature_spawn(S, target, at, 0); } }
        run(240);
        CHECK(S->creatures[c].hp < hp, "%s does nothing", d->id);
        if (d->ammo != NONE16) CHECK(slots_count(S->players[0].bag, BAG_SLOTS, d->ammo) < 100, "%s uses no ammo", d->id);
        if (w.v[STAT_energy_use] > 0) CHECK(slots_count(S->players[0].bag, BAG_SLOTS, cell) < 3, "%s uses no cell", d->id);
        tried++;
    }
    printf("  %d weapons and tools from data/ tried\n", tried);
    stage();
    C = made;
    S->c = made;
    free(real);
}

/* Random play may not crash, leak projectiles or give different results */
static u64 fuzz(void) {
    stage();
    S->rng = rng_seed(99);
    S->tick = 0;
    rng r = rng_seed(5);
    u64 h = 0;
    for (int n = 0; n < 6000; n++) {
        if (n % 200 == 0) {
            hold((int)rng_below(&r, (u32)C->item_count), 1 + (int)rng_below(&r, 5), (int)rng_below(&r, 60));
            S->players[0].bag[5] = stack_make(C, AMMO, 50, 50);
            S->players[0].life.health = 100;
            S->players[0].life.dead = 0;
        }
        if (n % 97 == 0) creature_spawn(S, (int)rng_below(&r, C_COUNT), v3(rng_range(&r, -10, 10), GROUND_Y, rng_range(&r, -10, 10)), 0);
        if (n % 500 == 0 && S->piece_top < 20) wall((int)rng_below(&r, P_COUNT), rng_range(&r, -9, -2));
        IN.attack = rng_below(&r, 4) != 0;
        IN.aim = rng_below(&r, 2) != 0;
        S->players[0].yaw += rng_range(&r, -0.1f, 0.1f);
        S->players[0].pitch = rng_range(&r, -1, 0.5f);
        S->event_count = 0;
        creatures_tick(S);
        run(1);
        h = hash_bytes(S->creatures[0].used ? &S->creatures[0].hp : &S->players[0].draw, 4, h ^ S->rng.state);
    }
    return h;
}

int main(void) {
    make_content();
    stage_new();
    test_grid();
    test_hands_and_wear();
    test_ammo();
    test_heat_and_recoil();
    test_spread();
    test_tunnelling();
    test_explosion();
    test_recovery();
    test_death();
    test_defences();
    test_spikes();
    test_real_weapons();
    const u64 a = fuzz(), b = fuzz();
    CHECK(a == b, "same input, different result");
    sim_destroy(S);
    free(C);
    printf(failures ? "combat: %d failures\n" : "combat: ok\n", failures);
    return failures != 0;
}
