/* A recorded single-player game: one fixed script that walks, gathers, loots, crafts, builds, wires devices, researches,
 * fights, sleeps, sits out a raid, dies, comes back, saves and loads. Checkpoints of the state are compared with
 * tests/replay_expected.h, so a change to the rules that was not meant shows up here.
 *
 * The content, the ground and the layout are made by hand: neither data/ nor the world generator can move the recording.
 * The script only does what a player at the keyboard could: it looks at things before using them and stays in reach.
 *
 * Two numbers per checkpoint: sim_hash, and a digest that reads the state through the few accessors below. The digest
 * does not depend on how sim is laid out, so it stays comparable when the struct changes.
 *
 * REPLAY_RECORD=1  print a new replay_expected.h (only when a rule change is intended, and say so in the commit)
 * REPLAY_LOG=1     say what the script does      REPLAY_TIME=1  time the ticks of the first run
 * REPLAY_PARTS=1   which part of a tick takes how much of it */
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define link posix_link
#include <unistd.h>
#undef link

/* --- everything that knows where things are in sim --- */
#define ME(s) (&(s)->players[0])
#define MY_TARGET(s) ((s)->players[0].target)
#define OPEN_BOX(s) ((s)->players[0].open_container)
#define OPEN_DEVICE(s) ((s)->players[0].open_device)
#define KNOWN(s) ((s)->players[0].known)
#define STUDIED(s) ((s)->players[0].studied)
#define INSIGHT(s) ((s)->players[0].insight)
#define STATS(s) (&(s)->players[0].stats)
#define GOD(s) ((s)->players[0].cheats.god)
#define NOCLIP(s) ((s)->players[0].cheats.noclip)
#define BUILD_FREE(s) ((s)->players[0].cheats.build_free)
#define CRAFT_FREE(s) ((s)->players[0].cheats.craft_free)
#define RAID_HEAT(s) ((s)->bases[0].heat)
#define RAID_TIMER(s) ((s)->bases[0].timer)
#define RAID_ACTIVE(s) ((s)->bases[0].raid)
/* Every command goes through the checks a server makes of a stranger. The script is an honest client that never lags:
 * nothing it sends may be refused, except a key pressed in the moment of dying. */
static int refused_dead, refused_else;
static void tick_one(sim *s, const sim_input *in, const sim_cmd *cmds, int n) {
    sim_tick(s, in, 1, cmds, n);
    for (int i = 0; i < s->refusal_count; i++) {
        const sim_refusal *r = &s->refusals[i];
        if (r->reason == REFUSE_DEAD) refused_dead++; else refused_else++;
        if (getenv("REPLAY_LOG")) fprintf(stderr, "  refused at tick %llu: command %d, reason %d\n", (unsigned long long)r->tick, r->cmd, r->reason);
    }
}
static void give(sim *s, item_stack st) { player_give(s, 0, st); }
static vec3 eye_of(const sim *s) { return player_eye(s, 0); }
static void snap(const sim *s, int def, vec3 origin, vec3 dir, float yaw, placement *out) { build_snap(s, 0, def, origin, dir, yaw, out); }
static void begin_raid(sim *s, float strength) { raid_start(s, 0, strength); }
static int mine(const sim_event *e) { (void)e; return 1; }                   /* is this event for the player? */
/* --- end of the accessors --- */

static int failures, logging;
#define CHECK(x, ...) do { if (!(x)) { failures++; printf("FAIL %s:%d %s: ", __func__, __LINE__, #x); printf("" __VA_ARGS__); printf("\n"); } } while (0)

/* --- content --- */

enum { M_WOOD, M_STONE, M_IRON, M_FUR, M_COUNT };
enum { I_LOG, I_STONE, I_IRON, I_HIDE, I_PLANK, I_TORCH, I_AXE, I_SPEAR, I_BOW, I_ARROW, I_GUN, I_ROUND, I_GRENADE, I_MEAT, I_STEAK, I_BERRY, I_WATER, I_BANDAGE, I_COAT,
       I_MASK, I_PRINT, I_RELIC, I_BLADE, I_HAFT, I_PART1, I_COUNT = I_PART1 + 5 };
enum { R_PLANK, R_ARROW, R_BLADE, R_HAFT, R_AXE, R_STEAK, R_ROUND, R_COUNT };
enum { RS_BALLISTICS, RS_STEEL, RS_SECRET, RS_COUNT };
enum { P_FOUNDATION, P_FLOOR, P_WALL, P_DOORWAY, P_DOOR, P_ROOF, P_BENCH, P_FIRE, P_CHEST, P_BED, P_STUDY, P_GENERATOR, P_LAMP, P_SWITCH, P_TURRET, P_ALARM, P_CORE, P_STONE_WALL, P_COUNT };
enum { C_WOLF, C_BOAR, C_DEER, C_THUG, C_GUNNER, C_SCOUT, C_ASSAULT, C_KNIFER, C_COUNT };
enum { N_TREE, N_BUSH, N_ROCK, N_COUNT };
enum { L_CRATE, L_GAME, L_POCKETS, L_COUNT };

static content *C;

static int add_model(const char *id, const box *b, int n) {
    model_def *m = &C->models[C->model_count];
    snprintf(m->id, sizeof m->id, "%s", id);
    m->box_first = (u16)C->box_count; m->box_count = (u16)n; m->radius = 2; m->height = 3;
    for (int i = 0; i < n; i++) C->boxes[C->box_count++] = b[i];
    return C->model_count++;
}

static item_def *item(int i, const char *id, item_kind kind, int material, int stack, float weight) {
    item_def *d = &C->items[i];
    snprintf(d->id, sizeof d->id, "%s", id);
    snprintf(d->name, sizeof d->name, "%s", id);
    d->kind = (u8)kind; d->material = (u8)material; d->stack_max = (u16)stack;
    d->wear = d->part = 0xff;
    d->model = d->ammo = d->teaches = NONE16;
    for (int k = 0; k < STAT_COUNT; k++) d->scale.v[k] = 1;
    for (int k = 0; k < 4; k++) d->salvage[k].item = NONE16;
    d->stats.v[STAT_weight] = weight;
    return d;
}
#define SET(d, stat, value) (d)->stats.v[STAT_##stat] = (value)

static piece_def *add_piece(int i, const char *id, int shape, int kind, const box *b, int n) {
    piece_def *p = &C->pieces[i];
    snprintf(p->id, sizeof p->id, "%s", id); snprintf(p->name, sizeof p->name, "%s", id);
    p->shape = (u8)shape; p->device = (u8)kind; p->model = (u16)add_model(id, b, n);
    p->research = p->upgrade_to = NONE16;
    p->hp = 200; p->load = 1.4f; p->strength = 8;
    p->cost[0] = (amount){ I_PLANK, 2 }; p->cost_count = 1;
    return p;
}
static piece_def *add_prop(int i, const char *id, int kind, vec3 half) {
    const box b = { { 0, half.y, 0 }, half };
    return add_piece(i, id, SHAPE_PROP, kind, &b, 1);
}

static void make_content(void) {
    C = calloc(1, sizeof *C);
    C->carry = 40;                                           /* as when the game was recorded */
    C->material_count = M_COUNT;
    C->materials[M_WOOD] = (material_def){ "wood", "Wood", 1u << MC_wood, 2, 6, 0.2f, 1.5f, 1.2f, 5 };
    C->materials[M_STONE] = (material_def){ "stone", "Stone", 1u << MC_stone, 6, 1, 0.5f, 7, 6, 2 };
    C->materials[M_IRON] = (material_def){ "iron", "Iron", 1u << MC_metal, 5, 3, 6, 6, 7, 1 };
    C->materials[M_FUR] = (material_def){ "fur", "Fur", 1u << MC_leather, 1, 7, 0, 2, 1, 8 };

    C->item_count = I_COUNT;
    item(I_LOG, "log", ITEM_MATERIAL, M_WOOD, 50, 0.2f)->fuel = 60;
    item(I_STONE, "stone", ITEM_MATERIAL, M_STONE, 50, 0.3f);
    item(I_IRON, "iron", ITEM_MATERIAL, M_IRON, 50, 0.3f);
    item(I_HIDE, "hide", ITEM_MATERIAL, M_FUR, 20, 0.3f);
    item(I_PLANK, "plank", ITEM_COMPONENT, M_WOOD, 100, 0.04f);
    item_def *d = item(I_TORCH, "torch", ITEM_TOOL, M_WOOD, 1, 0.5f);       /* what a new game starts with */
    SET(d, light, 8); SET(d, durability, 400); SET(d, chop, 1.6f); SET(d, mine, 1.2f); SET(d, damage, 6); SET(d, rate, 1.6f);
    d = item(I_AXE, "axe", ITEM_TOOL, 0xff, 1, 1.5f);
    d->attack = ATTACK_MELEE; d->damage_type = DMG_SLASH; d->slots[PART_HEAD] = d->slots[PART_HAFT] = 2; d->salvage[0] = (amount){ I_IRON, 1 }; d->insight = 6;
    SET(d, damage, 14); SET(d, rate, 1.3f); SET(d, reach, 2.1f); SET(d, durability, 150); SET(d, chop, 2);
    d = item(I_SPEAR, "spear", ITEM_WEAPON, M_WOOD, 1, 1.2f);
    d->attack = ATTACK_MELEE; d->damage_type = DMG_PIERCE; SET(d, damage, 22); SET(d, rate, 1); SET(d, reach, 2.8f); SET(d, durability, 120);
    d = item(I_BOW, "bow", ITEM_WEAPON, M_WOOD, 1, 0.8f);
    d->attack = ATTACK_BOW; d->damage_type = DMG_PIERCE; d->ammo = I_ARROW; SET(d, damage, 30); SET(d, rate, 1.2f); SET(d, velocity, 50); SET(d, durability, 150); SET(d, spread, 1); SET(d, range, 80);
    item(I_ARROW, "arrow", ITEM_AMMO, M_WOOD, 50, 0.05f)->stats.v[STAT_damage] = 4;
    d = item(I_GUN, "gun", ITEM_WEAPON, M_IRON, 1, 2);
    d->attack = ATTACK_GUN; d->damage_type = DMG_BULLET; d->ammo = I_ROUND;
    SET(d, damage, 26); SET(d, rate, 3); SET(d, magazine, 8); SET(d, reload, 1.2f); SET(d, velocity, 300); SET(d, spread, 1.2f); SET(d, recoil, 3); SET(d, noise, 45); SET(d, durability, 300); SET(d, range, 120);
    d = item(I_ROUND, "round", ITEM_AMMO, M_IRON, 100, 0.02f); SET(d, damage, 6); SET(d, penetration, 0.2f);
    d = item(I_GRENADE, "grenade", ITEM_WEAPON, M_IRON, 10, 0.4f);
    d->attack = ATTACK_THROW; d->damage_type = DMG_EXPLOSIVE; SET(d, damage, 90); SET(d, rate, 1); SET(d, blast, 5); SET(d, velocity, 15);
    d = item(I_MEAT, "meat", ITEM_CONSUMABLE, 0xff, 20, 0.3f); d->food = 12; d->spoil_hours = 12; d->salvage[0] = (amount){ I_HIDE, 0 };
    d = item(I_STEAK, "steak", ITEM_CONSUMABLE, 0xff, 20, 0.3f); d->food = 35; d->warmth = 0.5f; d->spoil_hours = 48;
    d = item(I_BERRY, "berry", ITEM_CONSUMABLE, 0xff, 50, 0.05f); d->food = 4; d->drink = 2; d->spoil_hours = 30;
    d = item(I_WATER, "water", ITEM_CONSUMABLE, 0xff, 5, 0.5f); d->drink = 40;
    d = item(I_BANDAGE, "bandage", ITEM_CONSUMABLE, 0xff, 10, 0.1f); d->heal = 25; d->stop_bleeding = 60; d->cure_infection = 10;
    d = item(I_COAT, "coat", ITEM_WEARABLE, M_FUR, 1, 2);
    d->wear = WEAR_TORSO; SET(d, cold, 14); SET(d, armor, 30); SET(d, durability, 300); SET(d, carry, 10);
    d = item(I_MASK, "mask", ITEM_WEARABLE, 0xff, 1, 0.3f);
    d->wear = WEAR_FACE; SET(d, toxin, 60); SET(d, dust, 60); SET(d, durability, 50);
    item(I_PRINT, "print", ITEM_BLUEPRINT, 0xff, 1, 0)->teaches = RS_SECRET;
    d = item(I_RELIC, "relic", ITEM_MISC, 0xff, 5, 0.5f); d->insight = 40; d->salvage[0] = (amount){ I_IRON, 2 };
    d = item(I_BLADE, "blade", ITEM_PART, 0xff, 5, 0.6f);
    d->part = PART_HEAD; d->damage_type = DMG_SLASH; SET(d, damage, 10); SET(d, chop, 1.5f); SET(d, durability, 150);
    d = item(I_HAFT, "haft", ITEM_PART, 0xff, 5, 0.5f);
    d->part = PART_HAFT; SET(d, damage, 2); SET(d, durability, 80); d->scale.v[STAT_rate] = 1.1f;
    for (int i = 0; i < 5; i++) { char id[32]; snprintf(id, sizeof id, "climate_part_%d", i + 1); item(I_PART1 + i, id, ITEM_MISC, 0xff, 1, 1); }
    for (int i = 0; i < I_COUNT; i++) C->items[i].era = i == I_TORCH ? ERA_STONE : ERA_SCRAP;   /* the starting kit is the first stone age light */

    C->research_count = RS_COUNT;
    C->research[RS_BALLISTICS] = (research_def){ .id = "ballistics", .name = "Ballistics", .era = ERA_STONE, .cost = 10 };
    C->research[RS_STEEL] = (research_def){ .id = "steel", .name = "Steel", .era = ERA_SCRAP, .cost = 15, .prereq_count = 1, .prereqs = { RS_BALLISTICS } };
    C->research[RS_SECRET] = (research_def){ .id = "secret", .name = "Secret", .era = ERA_STONE, .cost = 99, .blueprint_only = 1 };

    C->recipe_count = R_COUNT;
    const ingredient log1 = { .item = I_LOG, .count = 1 }, wood1 = { .item = NONE16, .classes = 1u << MC_wood, .count = 1, .role = 1 }, metal2 = { .item = NONE16, .classes = 1u << MC_metal, .count = 2, .role = 1 };
    C->recipes[R_PLANK] = (recipe_def){ .id = "plank", .name = "plank", .station = STATION_HAND, .research = NONE16, .input_count = 1, .inputs = { log1 }, .output_count = 1, .outputs = { { I_PLANK, 4 } }, .seconds = 0.4f, .skill = SKILL_CRAFTING };
    C->recipes[R_ARROW] = (recipe_def){ .id = "arrow", .name = "arrow", .station = STATION_HAND, .research = NONE16, .input_count = 2, .inputs = { { .item = I_PLANK, .count = 1 }, { .item = I_STONE, .count = 1 } },
                                        .output_count = 1, .outputs = { { I_ARROW, 4 } }, .seconds = 0.8f, .skill = SKILL_CRAFTING };
    C->recipes[R_BLADE] = (recipe_def){ .id = "blade", .name = "blade", .station = STATION_HAND, .research = NONE16, .input_count = 1, .inputs = { metal2 }, .output_count = 1, .outputs = { { I_BLADE, 1 } }, .seconds = 1, .skill = SKILL_SMITHING };
    C->recipes[R_HAFT] = (recipe_def){ .id = "haft", .name = "haft", .station = STATION_HAND, .research = NONE16, .input_count = 1, .inputs = { wood1 }, .output_count = 1, .outputs = { { I_HAFT, 1 } }, .seconds = 0.5f, .skill = SKILL_CRAFTING };
    C->recipes[R_AXE] = (recipe_def){ .id = "axe", .name = "axe", .station = STATION_WORKBENCH, .station_tier = 1, .research = NONE16, .input_count = 2, .assembles = 1,
                                      .inputs = { { .item = I_BLADE, .count = 1, .role = 1 }, { .item = I_HAFT, .count = 1 } }, .output_count = 1, .outputs = { { I_AXE, 1 } }, .seconds = 1.5f, .skill = SKILL_SMITHING };
    C->recipes[R_STEAK] = (recipe_def){ .id = "steak", .name = "steak", .station = STATION_CAMPFIRE, .station_tier = 1, .research = NONE16, .input_count = 1, .inputs = { { .item = I_MEAT, .count = 1 } },
                                        .output_count = 1, .outputs = { { I_STEAK, 1 } }, .seconds = 2, .temperature = 150, .skill = SKILL_COOKING };
    C->recipes[R_ROUND] = (recipe_def){ .id = "round", .name = "round", .station = STATION_WORKBENCH, .station_tier = 1, .research = RS_BALLISTICS, .input_count = 1, .inputs = { { .item = I_IRON, .count = 1 } },
                                        .output_count = 1, .outputs = { { I_ROUND, 6 } }, .seconds = 1, .skill = SKILL_SMITHING };

    static const box foundation[] = { { { 0, -0.75f, 0 }, { 1.5f, 0.75f, 1.5f } } }, floor_[] = { { { 0, -0.1f, 0 }, { 1.5f, 0.1f, 1.5f } } }, wall[] = { { { 0, 1.45f, 0 }, { 1.5f, 1.45f, 0.1f } } };
    static const box doorway[] = { { { -1.05f, 1.45f, 0 }, { 0.45f, 1.45f, 0.1f } }, { { 1.05f, 1.45f, 0 }, { 0.45f, 1.45f, 0.1f } }, { { 0, 2.6f, 0 }, { 0.6f, 0.3f, 0.1f } } };
    static const box door[] = { { { 0.6f, 1.14f, 0 }, { 0.59f, 1.14f, 0.05f } } };
    static box slope[10];
    for (int i = 0; i < 10; i++) slope[i] = (box){ { 0, 0.15f + 0.3f * (float)i, 1.35f - 0.3f * (float)i }, { 1.5f, 0.15f, 0.16f } };
    C->piece_count = P_COUNT;
    add_piece(P_FOUNDATION, "foundation", SHAPE_FOUNDATION, DEVICE_NONE, foundation, 1)->airtight = 1;
    piece_def *p = add_piece(P_FLOOR, "floor", SHAPE_FLOOR, DEVICE_NONE, floor_, 1); p->airtight = p->needs_support = 1;
    p = add_piece(P_WALL, "wall", SHAPE_WALL, DEVICE_NONE, wall, 1); p->airtight = p->needs_support = 1;
    add_piece(P_DOORWAY, "doorway", SHAPE_DOORWAY, DEVICE_NONE, doorway, 3)->needs_support = 1;
    p = add_piece(P_DOOR, "door", SHAPE_DOOR, DEVICE_NONE, door, 1); p->airtight = p->needs_support = 1;
    p = add_piece(P_ROOF, "roof", SHAPE_ROOF, DEVICE_NONE, slope, 10); p->airtight = p->needs_support = 1;
    p = add_prop(P_BENCH, "bench", DEVICE_STATION, v3(0.7f, 0.45f, 0.4f)); p->station = STATION_WORKBENCH; p->station_tier = 2; p->slots = 8;
    p = add_prop(P_FIRE, "fire", DEVICE_STATION, v3(0.45f, 0.15f, 0.45f)); p->station = STATION_CAMPFIRE; p->station_tier = 1; p->max_temperature = 600; p->heat = 1000; p->slots = 4; p->noise = 2;
    add_prop(P_CHEST, "chest", DEVICE_CONTAINER, v3(0.5f, 0.35f, 0.3f))->slots = 16;
    add_prop(P_BED, "bed", DEVICE_BED, v3(0.5f, 0.25f, 1.0f));
    p = add_prop(P_STUDY, "study", DEVICE_STATION, v3(0.6f, 0.5f, 0.4f)); p->station = STATION_RESEARCH; p->station_tier = 1; p->slots = 0;
    p = add_prop(P_GENERATOR, "generator", DEVICE_GENERATOR, v3(0.7f, 0.55f, 0.45f)); p->power = 500; p->slots = 4; p->noise = 40; p->heat = 200;
    p = add_prop(P_LAMP, "lamp", DEVICE_LIGHT, v3(0.15f, 0.6f, 0.15f)); p->power = -50; p->light_radius = 8;
    add_prop(P_SWITCH, "switch", DEVICE_SWITCH, v3(0.15f, 0.5f, 0.1f));
    p = add_prop(P_TURRET, "turret", DEVICE_TURRET, v3(0.4f, 0.6f, 0.4f)); p->range = 28; p->slots = 4; p->noise = 30; p->tier = 1;
    p = add_prop(P_ALARM, "alarm", DEVICE_ALARM, v3(0.15f, 0.5f, 0.15f)); p->power = -10; p->range = 30;
    p = add_prop(P_CORE, "core", DEVICE_CLIMATE_CORE, v3(1, 1.5f, 1)); p->hp = 1e6f; p->cost_count = 0;
    p = add_piece(P_STONE_WALL, "stone_wall", SHAPE_WALL, DEVICE_NONE, wall, 1); p->airtight = p->needs_support = 1; p->hp = 600; p->cost[0] = (amount){ I_IRON, 1 };
    C->pieces[P_WALL].upgrade_to = P_STONE_WALL;

    const creature_def base = { .attack = ATTACK_MELEE, .damage_type = DMG_SLASH, .loot = NONE16, .weapon_model = NONE16, .model = NONE16, .biomes = 0xff, .hp = 70, .speed = 2, .run_speed = 6.5f, .damage = 7,
                                .attack_rate = 1, .attack_range = 1.4f, .sight = 45, .hearing = 30, .radius = 0.4f, .height = 1, .scale = 1, .group = 1, .density = 14, .night_factor = 1, .bleed = 0.15f, .infect = 0.05f };
    creature_def *c = C->creatures;
    for (int i = 0; i < C_COUNT; i++) c[i] = base;
    c[C_WOLF].mind = MIND_PREDATOR; c[C_WOLF].group = 3; c[C_WOLF].night_factor = 3; c[C_WOLF].raid_cost = 4; c[C_WOLF].loot = L_GAME;
    c[C_BOAR].mind = MIND_TERRITORIAL; c[C_BOAR].hp = 120; c[C_BOAR].loot = L_GAME;
    c[C_DEER].mind = MIND_PREY; c[C_DEER].group = 4; c[C_DEER].damage = 0; c[C_DEER].loot = L_GAME; c[C_DEER].density = 20;
    c[C_THUG].mind = MIND_HUMAN; c[C_THUG].loot = L_POCKETS; c[C_THUG].height = 1.8f; c[C_THUG].run_speed = 5; c[C_THUG].raid_cost = 5; c[C_THUG].density = 4; c[C_THUG].poison = 0.1f;
    c[C_GUNNER] = c[C_THUG]; c[C_GUNNER].attack = ATTACK_GUN; c[C_GUNNER].damage_type = DMG_BULLET; c[C_GUNNER].attack_range = 32; c[C_GUNNER].attack_rate = 1.5f; c[C_GUNNER].damage = 5; c[C_GUNNER].raid_cost = 8;
    c[C_SCOUT].mind = MIND_DRONE; c[C_SCOUT].flying = 1; c[C_SCOUT].attack = ATTACK_NONE; c[C_SCOUT].damage = 0; c[C_SCOUT].density = 3; c[C_SCOUT].radius = 0.3f; c[C_SCOUT].height = 0.4f; c[C_SCOUT].hp = 30;
    c[C_ASSAULT] = c[C_SCOUT]; c[C_ASSAULT].attack = ATTACK_BEAM; c[C_ASSAULT].damage_type = DMG_ENERGY; c[C_ASSAULT].damage = 6; c[C_ASSAULT].attack_range = 22; c[C_ASSAULT].raid_cost = 15; c[C_ASSAULT].attack_rate = 1.2f; c[C_ASSAULT].density = 0;
    c[C_KNIFER].mind = MIND_HUMAN; c[C_KNIFER].hp = 5; c[C_KNIFER].damage = 30; c[C_KNIFER].density = 0; c[C_KNIFER].height = 1.7f; c[C_KNIFER].poison = 0.5f;   /* deadly and frail */
    static const char *const names[] = { "wolf", "boar", "deer", "thug", "gunner", "scout", "assault", "knifer" };
    for (int i = 0; i < C_COUNT; i++) { snprintf(c[i].id, sizeof c[i].id, "%s", names[i]); snprintf(c[i].name, sizeof c[i].name, "%s", names[i]); }
    C->creature_count = C_COUNT;

    static const box trunk[] = { { { 0, 2, 0 }, { 0.3f, 2, 0.3f } } }, boulder[] = { { { 0, 0.5f, 0 }, { 0.7f, 0.5f, 0.7f } } }, crate[] = { { { 0, 0.4f, 0 }, { 0.5f, 0.4f, 0.4f } } };
    const int tree_model = add_model("tree", trunk, 1), rock_model = add_model("rock", boulder, 1), crate_model = add_model("crate", crate, 1), bush_model = add_model("bush", 0, 0);
    C->node_count = N_COUNT;
    const node_def any = { .stump_model = NONE16, .model = NONE16, .min_scale = 1, .max_scale = 1, .density = { 1, 1, 1, 1, 1 }, .min_height = -100, .max_height = 1000, .max_slope = 90, .grounds = 0xff,
                           .yield = { { NONE16, 0 }, { NONE16, 0 }, { NONE16, 0 }, { NONE16, 0 } }, .finish = { { NONE16, 0 }, { NONE16, 0 }, { NONE16, 0 } } };
    C->nodes[N_TREE] = any; C->nodes[N_BUSH] = any; C->nodes[N_ROCK] = any;
    node_def *n = &C->nodes[N_TREE];
    snprintf(n->id, sizeof n->id, "tree"); snprintf(n->name, sizeof n->name, "Tree");
    n->tool = TOOL_CHOP; n->min_power = 1; n->model = (u16)tree_model; n->hp = 8; n->respawn_hours = 0.05f; n->yield[0] = (amount){ I_LOG, 1 }; n->finish[0] = (amount){ I_LOG, 4 };
    n = &C->nodes[N_BUSH];
    snprintf(n->id, sizeof n->id, "bush"); snprintf(n->name, sizeof n->name, "Bush");
    n->pickup = 1; n->hp = 1; n->model = (u16)bush_model; n->respawn_hours = 0.1f; n->finish[0] = (amount){ I_BERRY, 3 };
    n = &C->nodes[N_ROCK];
    snprintf(n->id, sizeof n->id, "rock"); snprintf(n->name, sizeof n->name, "Rock");
    n->tool = TOOL_MINE; n->min_power = 1; n->model = (u16)rock_model; n->hp = 5; n->respawn_hours = 0; n->yield[0] = (amount){ I_STONE, 1 }; n->yield[1] = (amount){ I_IRON, 1 }; n->finish[0] = (amount){ I_STONE, 3 };
    C->loot_count = L_COUNT;
    C->loot[L_CRATE] = (loot_def){ .id = "crate", .model = (u16)crate_model, .rolls_min = 4, .rolls_max = 7, .entry_count = 5,
                                   .entries = { { I_IRON, 2, 9, 3 }, { I_ROUND, 5, 20, 2 }, { I_WATER, 1, 2, 1 }, { I_BANDAGE, 1, 2, 1 }, { I_RELIC, 1, 1, 1 } } };
    C->loot[L_POCKETS] = (loot_def){ .id = "pockets", .model = NONE16, .rolls_min = 1, .rolls_max = 2, .entry_count = 2, .entries = { { I_ROUND, 3, 9, 2 }, { I_BANDAGE, 1, 1, 1 } } };
    C->loot[L_GAME] = (loot_def){ .id = "game", .model = NONE16, .rolls_min = 1, .rolls_max = 3, .entry_count = 2, .entries = { { I_MEAT, 1, 3, 3 }, { I_HIDE, 1, 2, 1 } } };
}

/* --- the world: gentle ground, a pond, a marsh in the west --- */

static const vec3 pond = { 46, 0, -38 };
static float ground_height(float x, float z) {
    const float dx = x - pond.x, dz = z - pond.z, r = sqrtf(dx * dx + dz * dz);
    const float land = 3 + 0.5f * sinf(x * 0.045f) * cosf(z * 0.038f);
    return r < 22 ? lerpf(-3, land, smoothf(4, 22, r)) : land;
}

static const vec3 site = { 24, 0, 30 };           /* where the base goes */
static vec3 on_ground(const sim *s, float x, float z) { return v3(x, terrain_height(s->ground, x, z), z); }

static sim *make_world(u64 seed) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) exit(1);
    t->seed = seed;
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        const float wx = (float)x * TERRAIN_STEP - WORLD_HALF, wz = (float)z * TERRAIN_STEP - WORLD_HALF;
        t->height[z * TERRAIN_N + x] = ground_height(wx, wz);
        t->splat[z * TERRAIN_N + x] = 15u << 4 * GROUND_GRASS;
        t->biome[z * TERRAIN_N + x] = wx < -160 ? BIOME_MARSH : BIOME_FOREST;
    }
    sim *s = sim_create_on(C, seed, t);
    world_layout *w = s->layout;
    memset(w, 0, sizeof *w);
    w->poi_count = 3;
    /* Not a start: that is a camp where nobody comes to harm (test_camp), and this story has wolves and a death in it */
    w->pois[0] = (poi){ .kind = POI_GAS_STATION, .biome = BIOME_FOREST, .radius = 30, .pos = on_ground(s, 0, 0) };
    w->pois[1] = (poi){ .kind = POI_CLIMATE_STATION, .biome = BIOME_FOREST, .radius = 30, .pos = on_ground(s, 78, 44) };
    w->pois[2] = (poi){ .kind = POI_CAMP, .biome = BIOME_FOREST, .radius = 20, .pos = on_ground(s, -70, 96) };
    /* Nature on a jittered grid, with clearings where things get built */
    for (int gz = -24; gz <= 24; gz++) for (int gx = -24; gx <= 24; gx++) {
        const u32 h = hash_u32((u32)(gx + 64) * 131u + (u32)(gz + 64) * 7919u + 17u);
        const float x = (float)gx * 8 + (float)(h & 0xff) / 255 * 5 - 2.5f, z = (float)gz * 8 + (float)(h >> 8 & 0xff) / 255 * 5 - 2.5f;
        if ((h >> 28) > 5 || hypotf(x - site.x, z - site.z) < 17 || hypotf(x - pond.x, z - pond.z) < 24 || hypotf(x, z) < 4 || hypotf(x - 78, z - 44) < 8) continue;
        const u32 kind = h >> 16 & 7;
        w->nodes[w->node_count++] = (node_spawn){ .type = (u16)(kind < 4 ? N_TREE : kind < 6 ? N_BUSH : N_ROCK), .pos = on_ground(s, x, z), .yaw = (float)(h >> 20 & 0xff) * 0.0246f, .scale = 1 };
    }
    static const float crates[3][2] = { { 9, -11 }, { -14, 6 }, { 30, 10 } };
    for (int i = 0; i < 3; i++) w->loot[w->loot_count++] = (loot_spawn){ .table = L_CRATE, .pos = on_ground(s, crates[i][0], crates[i][1]) };

    /* The state follows the layout made above, as sim_create_on would have set it up */
    memset(s->containers, 0, sizeof s->containers);
    for (int i = 0; i < w->loot_count; i++) {
        s->containers[i] = (container){ .used = 1, .slots = 16, .kind = 1, .owner = (u32)i, .body = PHYS_NONE };
        for (int k = 0; k < CONTAINER_SLOTS; k++) s->containers[i].slot[k] = EMPTY_STACK;
    }
    s->container_top = w->loot_count;
    memset(s->nodes, 0, sizeof s->nodes);
    for (int i = 0; i < w->node_count; i++) s->nodes[i].hp = maxf(C->nodes[w->nodes[i].type].hp * w->nodes[i].scale, 0.1f);
    s->pieces[0].pos = w->pois[1].pos;
    sim_rebuild(s);
    player *p = ME(s);
    p->body.pos = p->spawn = on_ground(s, 0, 0);
    return s;
}

/* --- digest: the state read through the accessors, field by field --- */

#define MIX(field) h = hash_bytes(&(field), sizeof(field), h)
static u64 mix_stack(const item_stack *st, u64 h) {
    if (stack_empty(st)) return h * 31 + 7;
    MIX(st->item); MIX(st->count); MIX(st->durability); MIX(st->charge); MIX(st->quality); MIX(st->material); MIX(st->flags);
    for (int i = 0; i < STACK_PARTS; i++) { MIX(st->parts[i].item); MIX(st->parts[i].material); MIX(st->parts[i].quality); }
    return h;
}
static u64 mix_stacks(const item_stack *st, int n, u64 h) { for (int i = 0; i < n; i++) h = mix_stack(&st[i], h); return h; }
static u64 mix_body(const capsule_state *b, u64 h) { MIX(b->pos); MIX(b->vel); MIX(b->grounded); return h; }

static u64 digest(const sim *s) {
    u64 h = 0xd16e57;
    MIX(s->seed); MIX(s->tick); MIX(s->time); MIX(s->rng.state);
    const weather *w = &s->weather;
    MIX(w->kind); MIX(w->next); MIX(w->season); MIX(w->intensity); MIX(w->remaining); MIX(w->wind); MIX(w->wind_yaw); MIX(w->cloud); MIX(w->rain); MIX(w->snow); MIX(w->dust); MIX(w->acid); MIX(w->flood);
    const player *p = ME(s);
    const survival *l = &p->life;
    h = mix_body(&p->body, h);
    MIX(p->yaw); MIX(p->pitch);
    MIX(l->health); MIX(l->stamina); MIX(l->food); MIX(l->water); MIX(l->body_temp); MIX(l->wetness); MIX(l->toxicity); MIX(l->radiation);
    MIX(l->bleeding); MIX(l->infection); MIX(l->fracture); MIX(l->dead); MIX(l->sleeping);
    h = mix_stacks(p->bag, BAG_SLOTS, h);
    h = mix_stacks(p->worn, WEAR_COUNT, h);
    MIX(p->hotbar); MIX(p->crouching); MIX(p->swing); MIX(p->reload); MIX(p->draw); MIX(p->recoil_pitch); MIX(p->recoil_yaw);
    MIX(p->skill); MIX(p->spawn); MIX(p->bed_piece); MIX(p->fall_speed);
    for (int i = 0; i < QUEUE_LEN && p->craft[i].count; i++) {
        MIX(p->craft[i].recipe); MIX(p->craft[i].count); MIX(p->craft[i].progress);
        h = mix_stacks(p->craft[i].inputs, 6, h);
    }
    const u32 box_ = OPEN_BOX(s), dev = OPEN_DEVICE(s), insight = INSIGHT(s);
    MIX(box_); MIX(dev); MIX(insight);
    h = hash_bytes(KNOWN(s), MAX_RESEARCH, h);
    h = hash_bytes(STUDIED(s), MAX_ITEMS, h);
    MIX(s->climate_stage);
    const float heat = RAID_HEAT(s), timer = RAID_TIMER(s);
    const u8 active = RAID_ACTIVE(s), cheats[6] = { GOD(s), NOCLIP(s), BUILD_FREE(s), CRAFT_FREE(s), s->cheats.no_ai, s->cheats.no_weather };
    MIX(heat); MIX(timer); MIX(active); MIX(cheats);
    const sim_stats *t = STATS(s);
    MIX(t->kills); MIX(t->crafted); MIX(t->built); MIX(t->harvested); MIX(t->deaths); MIX(t->raids_survived); MIX(t->distance);
    for (int i = 0; i < s->piece_top; i++) {
        const piece *q = &s->pieces[i];
        if (!q->used) continue;
        MIX(i); MIX(q->def); MIX(q->open); MIX(q->on); MIX(q->device); MIX(q->pos); MIX(q->yaw); MIX(q->hp);
    }
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (!d->used) continue;
        MIX(i); MIX(d->kind); MIX(d->active); MIX(d->piece); MIX(d->container); MIX(d->filter); MIX(d->stored); MIX(d->water_stored); MIX(d->temperature);
        MIX(d->fuel); MIX(d->progress); MIX(d->timer); MIX(d->aim_yaw); MIX(d->aim_pitch);
        for (int k = 0; k < QUEUE_LEN && d->queue[k].count; k++) { MIX(d->queue[k].recipe); MIX(d->queue[k].count); h = mix_stacks(d->queue[k].inputs, 6, h); }
    }
    for (int i = 0; i < s->link_top; i++) {
        const link *k = &s->links[i];
        if (k->used) { MIX(i); MIX(k->kind); MIX(k->a); MIX(k->b); }
    }
    for (int i = 0; i < s->container_top; i++) {
        const container *k = &s->containers[i];
        if (!k->used) continue;
        MIX(i); MIX(k->slots); MIX(k->looted); MIX(k->kind); MIX(k->owner);
        if (k->kind == 2) MIX(k->pos);
        h = mix_stacks(k->slot, mini(k->slots, CONTAINER_SLOTS), h);
    }
    for (int i = 0; i < s->layout->node_count; i++) { MIX(s->nodes[i].hp); MIX(s->nodes[i].respawn); MIX(s->nodes[i].gone); }
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *k = &s->creatures[i];
        if (!k->used) continue;
        MIX(i); MIX(k->mode); MIX(k->raid); MIX(k->def); MIX(k->group);
        h = mix_body(&k->body, h);
        MIX(k->yaw); MIX(k->target_yaw); MIX(k->hp); MIX(k->timer); MIX(k->attack_timer); MIX(k->stun); MIX(k->burn); MIX(k->goal); MIX(k->home); MIX(k->target_piece);
    }
    for (int i = 0; i < MAX_DROPS; i++) {
        const drop *d = &s->drops[i];
        if (!d->used) continue;
        MIX(i); h = mix_stack(&d->stack, h);
        MIX(d->pos); MIX(d->vel); MIX(d->age);
    }
    for (int i = 0; i < MAX_PROJECTILES; i++) {
        const projectile *q = &s->projectiles[i];
        if (!q->used) continue;
        MIX(i); MIX(q->from_player); MIX(q->damage_type); MIX(q->kind); MIX(q->pos); MIX(q->vel); MIX(q->damage); MIX(q->penetration);
        MIX(q->blast); MIX(q->life); MIX(q->gravity); MIX(q->item);
        h = mix_stack(&q->thrown, h);
    }
    for (int i = 0; i < s->room_count; i++) { const room *r = &s->rooms[i]; MIX(r->airtight); MIX(r->cells); MIX(r->temperature); MIX(r->clean); }
    return h;
}

/* --- the recording --- */

enum { EVERY = 500, MAX_POINTS = 256 };
typedef struct point { u32 tick; u64 hash, digest; } point;
#include "replay_expected.h"

typedef struct run { point points[MAX_POINTS]; int count; int counts[EV_COUNT]; int refused, placed, opened; double ms; } run;
static run *R;
static sim *S;
static sim_input IN;
static sim_cmd queued[8];
static int queued_n;
static char save_path[512];

__attribute__((format(printf, 1, 2))) static void say(const char *fmt, ...) {
    if (!logging) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%6llu ", (unsigned long long)S->tick);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);   /* cpu time: other work on the machine counts less */ return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }

static void mark(void) {
    if (R->count < MAX_POINTS) R->points[R->count++] = (point){ (u32)S->tick, sim_hash(S), digest(S) };
}

static void step(void) {
    const double t0 = now_ms();
    tick_one(S, &IN, queued, queued_n);
    R->ms += now_ms() - t0;
    queued_n = 0;
    for (int i = 0; i < S->event_count; i++) {
        const sim_event *e = &S->events[i];
        if (!mine(e)) continue;
        R->counts[e->kind]++;
        if (logging && (e->kind == EV_MESSAGE || e->kind == EV_CRAFT_FAILED)) say("  \"%s\"", e->text);
        if (logging && e->kind == EV_PLAYER_HURT) say("  hurt %.1f, health %.0f at %.0f %.0f %.0f", (double)e->value, (double)ME(S)->life.health, (double)ME(S)->body.pos.x, (double)ME(S)->body.pos.y, (double)ME(S)->body.pos.z);
        if (logging && e->kind == EV_PLAYER_DIED) say("  died");
    }
    if (S->tick % EVERY == 0) mark();
}
static void wait(int ticks) { for (int i = 0; i < ticks; i++) step(); }
static void order(sim_cmd c) {
    if (!c.slots[0] && !c.slots[1]) for (int i = 0; i < 6; i++) c.slots[i] = NONE16;
    queued[queued_n++] = c;
    step();
}
static void order_kind(cmd_kind kind, u32 a, u32 b, u32 n) { order((sim_cmd){ .kind = kind, .a = a, .b = b, .n = n }); }
static int saw(event_kind k, u32 *index) {
    for (int i = 0; i < S->event_count; i++) if (S->events[i].kind == k && mine(&S->events[i])) { if (index) *index = S->events[i].index; return 1; }
    return 0;
}

static float flat_dist(vec3 a, vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static void still(void) { IN.move_x = IN.move_z = 0; IN.jump = IN.sprint = IN.crouch = IN.attack = IN.aim = 0; }
static void face(vec3 target) {
    const vec3 d = v3_norm(v3_sub(target, eye_of(S)));
    IN.yaw = atan2f(-d.x, -d.z);
    IN.pitch = asinf(clampf(d.y, -1, 1));
}
static void look_at(vec3 target) { still(); face(target); wait(2); }

static void fight(int ticks, int prey_too, float within);

/* Walks until `stop` metres away. Sidesteps when something is in the way, and turns on whatever bites. Returns 1 when it got there. */
static int walk_to(vec3 to, float stop, int budget, int sprint) {
    vec3 last = ME(S)->body.pos;
    int stuck = 0, dodge = 0;
    float health = ME(S)->life.health;
    for (int i = 0; i < budget && !ME(S)->life.dead; i++) {
        const vec3 at = ME(S)->body.pos;
        if (ME(S)->life.health < health - 3) fight(900, 0, 14);
        health = ME(S)->life.health;
        if (flat_dist(at, to) <= stop) { still(); return 1; }
        face(v3(to.x, eye_of(S).y, to.z));
        IN.move_z = -1;
        IN.sprint = (u8)sprint;
        IN.move_x = dodge > 0 ? (stuck & 1 ? 1.0f : -1.0f) : 0;
        if (dodge > 0) dodge--;
        IN.jump = dodge > 20 && ME(S)->in_water;
        step();
        if (i % 20 == 19) {
            if (flat_dist(ME(S)->body.pos, last) < 0.2f) { stuck++; dodge = 45; }
            last = ME(S)->body.pos;
        }
    }
    still();
    say("walk to %.1f %.1f gave up at %.1f %.1f %.1f, %.1f m short, carrying %.0f of %.0f, %d times stuck, health %.0f", (double)to.x, (double)to.z, (double)ME(S)->body.pos.x, (double)ME(S)->body.pos.y,
        (double)ME(S)->body.pos.z, (double)flat_dist(ME(S)->body.pos, to), (double)ME(S)->carry_weight, (double)ME(S)->carry_max, stuck, (double)ME(S)->life.health);
    return 0;
}

static int bag_slot(int item_id) {
    for (int i = 0; i < BAG_SLOTS; i++) if (!stack_empty(&ME(S)->bag[i]) && ME(S)->bag[i].item == item_id) return i;
    return -1;
}
static int bag_count(int item_id) { return slots_count(ME(S)->bag, BAG_SLOTS, item_id); }
/* Puts an item into a hotbar slot and takes it in the hand */
static int hold(int item_id, u32 hotbar) {
    const int at = bag_slot(item_id);
    if (at < 0) return 0;
    if ((u32)at != hotbar) order_kind(CMD_MOVE_STACK, (u32)at, hotbar, 0);
    if (ME(S)->hotbar != hotbar) order_kind(CMD_SELECT_HOTBAR, hotbar, 0, 0);
    return !stack_empty(&ME(S)->bag[hotbar]) && ME(S)->bag[hotbar].item == item_id;
}

static int nearest_node(int type, float max) {
    int best = -1;
    float least = max;
    for (int i = 0; i < S->layout->node_count; i++) {
        if (S->layout->nodes[i].type != type || S->nodes[i].gone) continue;
        const float d = flat_dist(S->layout->nodes[i].pos, ME(S)->body.pos);
        if (d < least) { least = d; best = i; }
    }
    return best;
}

static void take_all(void) {
    if (OPEN_BOX(S) >= MAX_CONTAINERS) return;
    const int slots = S->containers[OPEN_BOX(S)].slots;
    for (int i = 0; i < slots; i++) if (OPEN_BOX(S) < MAX_CONTAINERS && !stack_empty(&S->containers[OPEN_BOX(S)].slot[i])) order_kind(CMD_QUICK_MOVE, 200 + (u32)i, 0, 0);
}

/* Looks at a point and builds what the ghost shows there. The piece index or -1. */
static int build(int def, vec3 aim, float yaw) {
    look_at(aim);
    placement g;
    snap(S, def, eye_of(S), look_dir(ME(S)->yaw, ME(S)->pitch), yaw, &g);
    if (!g.ok) { say("no %s: %s", C->pieces[def].id, g.why); R->refused++; return -1; }
    order((sim_cmd){ .kind = CMD_BUILD, .a = (u32)def, .pos = g.pos, .yaw = g.yaw });
    u32 index = NONE32;
    if (!saw(EV_PIECE_PLACED, &index)) { say("%s refused", C->pieces[def].id); R->refused++; return -1; }
    R->placed++;
    return (int)index;
}

/* Where a piece is to be seen right now: a door leaf swings */
static vec3 piece_middle(int piece_index) {
    const piece *p = &S->pieces[piece_index];
    const phys_body *b = p->body < PHYS_MAX_BODIES ? phys_get(S->phys, p->body) : 0;
    return b && b->box_count ? v3_add(b->pos, yaw_rotate(v3_mul(b->boxes[0].center, b->scale), b->yaw)) : v3_add(p->pos, v3(0, 0.3f, 0));
}

/* Stands next to a piece and looks at it. 1 when it is what the eye meets. */
static int aim_piece(int piece_index, float stop) {
    if (piece_index < 0 || !S->pieces[piece_index].used) return 0;
    walk_to(S->pieces[piece_index].pos, stop, 1800, 0);
    look_at(piece_middle(piece_index));
    if (MY_TARGET(S).kind == BODY_PIECE && MY_TARGET(S).index == (u32)piece_index) return 1;
    say("piece %d is not what the eye meets (%d %u)", piece_index, (int)MY_TARGET(S).kind, MY_TARGET(S).index);
    return 0;
}
/* ... and presses the use key */
static int use_piece_at(int piece_index, float stop) {
    if (!aim_piece(piece_index, stop)) return 0;
    order_kind(CMD_INTERACT, 0, 0, 0);
    return 1;
}

/* The hut: its first foundation and its door. In and out goes through the doorway, opening the door when it is shut. */
static vec3 hut;
static int hut_door;
static int indoors(void) { const vec3 at = ME(S)->body.pos; return hut_door >= 0 && at.x > hut.x - 1.5f && at.x < hut.x + 4.5f && fabsf(at.z - hut.z) < 1.5f; }
static void through_door(int in) {
    if (hut_door < 0 || !S->pieces[hut_door].used || indoors() == in) return;
    walk_to(v3(hut.x + (in ? -3.0f : -0.7f), 0, hut.z), 0.3f, 3000, 0);
    if (!S->pieces[hut_door].open) { look_at(piece_middle(hut_door)); order_kind(CMD_INTERACT, 0, 0, 0); }
    walk_to(v3(hut.x + (in ? -0.7f : -3.0f), 0, hut.z), 0.3f, 1500, 0);
}
static void shut_door(void) {
    if (hut_door < 0 || !S->pieces[hut_door].used || !S->pieces[hut_door].open) return;
    look_at(piece_middle(hut_door));
    order_kind(CMD_INTERACT, 0, 0, 0);
}

/* --- fighting: what somebody does who wants to live --- */

static int nearest_threat(float max, int prey_too) {
    int best = -1;
    float least = max;
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *c = &S->creatures[i];
        if (!c->used || c->mode == CM_DEAD) continue;
        const creature_def *d = &C->creatures[c->def];
        if (!prey_too && (d->mind == MIND_PREY || (d->damage <= 0 && !c->raid))) continue;
        const float r = v3_dist(c->body.pos, ME(S)->body.pos);
        if (r < least) { least = r; best = i; }
    }
    return best;
}

/* `within` > 0: only what is that near, and done when nothing is */
static void fight(int ticks, int prey_too, float within) {
    for (int i = 0; i < ticks && !ME(S)->life.dead; i++) {
        const int k = nearest_threat(within > 0 ? within : 45, prey_too);
        still();
        if (k < 0 && within > 0) return;
        if (k < 0) { step(); continue; }
        const creature *c = &S->creatures[k];
        const creature_def *d = &C->creatures[c->def];
        const float r = v3_dist(c->body.pos, ME(S)->body.pos);
        const player *p = ME(S);
        const int gun = bag_slot(I_GUN), has_rounds = bag_count(I_ROUND) > 0 || (gun >= 0 && p->bag[gun].charge > 0);
        if (r > 3.5f && gun >= 0 && has_rounds) {
            if (gun != 1 || p->hotbar != 1) { hold(I_GUN, 1); continue; }
            if (!p->bag[1].charge && p->reload <= 0) { order_kind(CMD_RELOAD, 0, 0, 0); continue; }
            face(v3_add(c->body.pos, v3(0, d->height * 0.6f, 0)));
            IN.aim = 1;
            IN.attack = p->reload <= 0;
            if (r < 8) IN.move_z = 1;                       /* backing off */
        } else {
            const int blade = bag_slot(I_AXE) >= 0 ? I_AXE : bag_slot(I_SPEAR) >= 0 ? I_SPEAR : bag_slot(I_TORCH) >= 0 ? I_TORCH : -1;
            if (blade >= 0 && (bag_slot(blade) != 2 || p->hotbar != 2)) { if (!hold(blade, 2)) step(); continue; }
            if (blade < 0 && !stack_empty(&p->bag[p->hotbar])) {       /* fists: a free hand */
                u32 free_slot = 0;
                while (free_slot < HOTBAR - 1 && !stack_empty(&p->bag[free_slot])) free_slot++;
                order_kind(CMD_SELECT_HOTBAR, free_slot, 0, 0);
                continue;
            }
            face(v3_add(c->body.pos, v3(0, d->height * 0.5f, 0)));
            IN.attack = r < 3;
            IN.move_z = r > 1.8f ? -1 : 0;
            IN.sprint = r > 8;
        }
        if (p->life.bleeding > 30 && bag_slot(I_BANDAGE) >= 0) { order_kind(CMD_USE_ITEM, (u32)bag_slot(I_BANDAGE), 0, 0); continue; }
        step();
    }
    still();
}

static int find_corpse(float max) {
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *c = &S->creatures[i];
        if (!c->used || c->mode != CM_DEAD || v3_dist(c->body.pos, ME(S)->body.pos) > max) continue;
        for (int k = S->layout->loot_count; k < S->container_top; k++) if (S->containers[k].used && S->containers[k].kind == 2 && S->containers[k].owner == (u32)i) return i;   /* something in its pockets */
    }
    return -1;
}

static void loot_corpses(int most) {
    for (int n = 0; n < most; n++) {
        const int k = find_corpse(30);
        if (k < 0) return;
        const vec3 at = S->creatures[k].body.pos;
        walk_to(at, 1.6f, 3600, 0);
        wait(70);                                           /* its box settles once a second */
        look_at(v3_add(S->creatures[k].body.pos, v3(0, 0.25f, 0)));
        order_kind(CMD_INTERACT, 0, 0, 0);
        if (OPEN_BOX(S) == NONE32) { say("corpse %d did not open", k); return; }
        R->opened++;
        take_all();
        order_kind(CMD_CLOSE, 0, 0, 0);
        wait(90);                                           /* empty corpses go away */
    }
}

static void save_and_load(void) {
    char error[128] = "";
    CHECK(sim_save(S, save_path) == 0, "cannot write %s", save_path);
    const u64 before = digest(S);
    CHECK(sim_load(S, save_path, error, sizeof error) == 0, "%s", error);
    CHECK(before == digest(S), "a loaded game is not the game that was saved (tick %llu)", (unsigned long long)S->tick);
    say("saved and loaded");
}

/* --- the script --- */

static void script(void) {
    still();
    mark();

    /* Moving about */
    say("moving");
    IN.yaw = 0.4f; IN.move_z = -1;
    order_kind(CMD_SELECT_HOTBAR, 0, 0, 0);                  /* a new game begins with empty hands, the torch is in the first place */
    wait(89);
    IN.sprint = 1; wait(80);
    IN.sprint = 0; IN.jump = 1; wait(2); IN.jump = 0; wait(50);
    IN.crouch = 1; wait(40); IN.crouch = 0;
    IN.move_z = 0; IN.move_x = 1; wait(40);
    IN.move_x = -1; IN.yaw = -1.2f; wait(40);
    still();

    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_COAT), 0), 0, 0);        /* worn things carry easier */

    /* Berries, wood and stone */
    say("gathering");
    for (int n = 0; n < 4; n++) {
        const int bush = nearest_node(N_BUSH, 60);
        if (bush < 0) break;
        const vec3 at = S->layout->nodes[bush].pos;
        walk_to(at, 1.3f, 900, n & 1);
        look_at(v3_add(at, v3(0, 0.25f, 0)));
        if (MY_TARGET(S).kind == BODY_NODE) order_kind(CMD_INTERACT, 0, 0, 0);
        else { say("bush %d not in sight", bush); S->nodes[bush].respawn = 0; break; }
    }
    hold(I_TORCH, 0);
    for (int n = 0; n < 3; n++) {
        const int node = nearest_node(n == 2 ? N_ROCK : N_TREE, 80);
        if (node < 0) break;
        const vec3 at = S->layout->nodes[node].pos;
        walk_to(at, 1.25f, 2700, 0);
        face(v3_add(at, v3(0, n == 2 ? 0.5f : 1.2f, 0)));
        for (int i = 0; i < 900 && !S->nodes[node].gone; i++) { IN.attack = 1; step(); }
        still();
    }
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_BERRY), 0), 0, 0);

    /* The pond: wading, swimming, a drink */
    say("swimming");
    walk_to(v3(pond.x, 0, pond.z), 3, 4500, 1);
    wait(120);
    IN.crouch = 1; wait(40); IN.crouch = 0; IN.jump = 1; wait(60); IN.jump = 0;
    walk_to(v3(pond.x - 12.5f, 0, pond.z), 0.5f, 2700, 0);  /* ankle deep */
    still(); IN.yaw = -PI_F * 0.5f; IN.pitch = -1.0f; wait(3);   /* down at the deeper side */
    order_kind(CMD_INTERACT, 0, 0, 0);
    wait(20);
    order_kind(CMD_INTERACT, 0, 0, 0);

    /* A crate somebody left */
    say("looting");
    for (int i = 0; i < 2; i++) {
        const vec3 at = S->layout->loot[i].pos;
        walk_to(at, 1.5f, 4500, 1);
        look_at(v3_add(at, v3(0, 0.4f, 0)));
        order_kind(CMD_INTERACT, 0, 0, 0);
        if (OPEN_BOX(S) == (u32)i) { R->opened++; take_all(); } else say("crate %d did not open", i);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }

    /* Hand work on the way to the building site */
    say("crafting by hand");
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_PLANK, .b = NONE32, .n = 12 });
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_ARROW, .b = NONE32, .n = 3 });
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_BLADE, .b = NONE32, .n = 1 });
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_HAFT, .b = NONE32, .n = 2 });
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_ROUND, .b = NONE32, .n = 1 });            /* not known, and not by hand */
    order_kind(CMD_CRAFT_CANCEL, 3, NONE32, 0);
    order((sim_cmd){ .kind = CMD_CRAFT, .a = R_HAFT, .b = NONE32, .n = 1 });
    walk_to(on_ground(S, site.x - 4.2f, site.z), 0.3f, 7500, 0);
    wait(400);

    /* A hut of 2 x 1 modules with a door, and what goes into it */
    say("building");
    const int a = build(P_FOUNDATION, on_ground(S, site.x, site.z), 0);
    int door = -1, walls[6] = { -1, -1, -1, -1, -1, -1 };
    hut_door = -1;
    if (a >= 0) {
        const vec3 pa = hut = S->pieces[a].pos;
        walk_to(v3(pa.x - 2.6f, 0, pa.z), 0.3f, 1500, 0);
        build(P_FOUNDATION, v3(pa.x + 1.35f, pa.y, pa.z), 0);
        /* Walls from the inside, then out through the gap where the doorway goes */
        static const float edges[6][3] = { { 0, -1.5f, 1 }, { 0, 1.5f, 0 }, { 3, -1.5f, 1 }, { 3, 1.5f, 0 }, { 4.5f, 0, 0 }, { -1.5f, 0, 1 } };     /* 1: turned with R */
        for (int i = 0; i < 6; i++) {
            const vec3 edge = v3(pa.x + edges[i][0], pa.y, pa.z + edges[i][1]);
            walk_to(v3(edge.x + (i == 4 ? -2.2f : i == 5 ? -2.6f : 0), 0, edge.z + (i < 4 ? (edges[i][1] < 0 ? 2.2f : -2.2f) : 0.3f)), 0.3f, 1500, 0);
            const int w = walls[i] = build(i == 5 ? P_DOORWAY : P_WALL, v3_add(edge, v3(0, 1.4f, 0)), edges[i][2] * PI_F * 0.5f);
            if (i == 5 && w >= 0) hut_door = door = build(P_DOOR, v3_add(S->pieces[w].pos, v3(0, 1.2f, 0)), 0);
        }
        build(P_ROOF, v3(pa.x - 1.5f, pa.y + 2.95f, pa.z), PI_F * 0.5f);
        walk_to(v3(pa.x + 1.5f, 0, pa.z + 5), 0.4f, 1500, 0);
        build(P_ROOF, v3(pa.x + 3, pa.y + 2.95f, pa.z + 1.5f), 0);
    }
    /* The yard: a half circle of machines, open towards the hut */
    const vec3 yard = on_ground(S, site.x - 8, site.z + 8);
    walk_to(yard, 0.4f, 2700, 0);
    static const int furniture[] = { P_TURRET, P_BENCH, P_FIRE, P_CHEST, P_STUDY, P_GENERATOR, P_SWITCH, P_LAMP, P_ALARM };
    int made[P_COUNT];
    for (int i = 0; i < P_COUNT; i++) made[i] = -1;
    for (size_t i = 0; i < COUNT(furniture); i++) {
        const float angle = (20 + 29 * (float)i) * PI_F / 180;
        made[furniture[i]] = build(furniture[i], on_ground(S, yard.x + 3.2f * cosf(angle), yard.z + 3.2f * sinf(angle)), 0.3f * (float)i);
    }
    /* The bed goes indoors */
    if (door >= 0) {
        through_door(1);
        made[P_BED] = build(P_BED, v3(hut.x + 2.6f, hut.y, hut.z + 0.3f), 0);
        through_door(0);
        shut_door();
    }
    wait(120);

    /* Power: fuel in the generator, wires to lamp, alarm and switch */
    say("wiring");
    if (use_piece_at(made[P_GENERATOR], 1.6f) && OPEN_BOX(S) != NONE32) {
        order_kind(CMD_MOVE_STACK, (u32)maxi(bag_slot(I_LOG), 0), 200, 6);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    const int wires[3][2] = { { P_GENERATOR, P_SWITCH }, { P_SWITCH, P_LAMP }, { P_GENERATOR, P_ALARM } };
    for (int i = 0; i < 3; i++) {
        const int from = made[wires[i][0]], to = made[wires[i][1]];
        if (from < 0 || to < 0) continue;
        walk_to(S->pieces[to].pos, 1.6f, 1500, 0);
        look_at(piece_middle(to));
        order_kind(CMD_LINK, S->pieces[from].device, S->pieces[to].device, LINK_POWER);
    }
    use_piece_at(made[P_SWITCH], 1.5f);                     /* off */
    wait(90);
    use_piece_at(made[P_SWITCH], 1.5f);                     /* on */
    if (use_piece_at(made[P_TURRET], 1.6f) && OPEN_BOX(S) != NONE32) {
        order_kind(CMD_MOVE_STACK, (u32)maxi(bag_slot(I_ROUND), 0), 200, 30);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    save_and_load();

    /* The bench and the fire */
    say("stations");
    if (use_piece_at(made[P_BENCH], 1.6f) && OPEN_DEVICE(S) != NONE32) {
        const u32 dev = OPEN_DEVICE(S);
        order((sim_cmd){ .kind = CMD_CRAFT, .a = R_AXE, .b = dev, .n = 1 });
        wait(150);
        take_all();
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    if (use_piece_at(made[P_FIRE], 1.5f) && OPEN_DEVICE(S) != NONE32) {
        const u32 dev = OPEN_DEVICE(S);
        order_kind(CMD_MOVE_STACK, (u32)maxi(bag_slot(I_LOG), 0), 200, 4);
        order((sim_cmd){ .kind = CMD_CRAFT, .a = R_STEAK, .b = dev, .n = 2 });
        wait(900);
        take_all();
        order_kind(CMD_TOGGLE_DEVICE, dev, 0, 0);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    if (use_piece_at(made[P_CHEST], 1.5f) && OPEN_BOX(S) != NONE32) {
        order_kind(CMD_QUICK_MOVE, (u32)maxi(bag_slot(I_STONE), 0), 0, 0);
        order_kind(CMD_MOVE_STACK, (u32)maxi(bag_slot(I_PLANK), 0), 205, 10);
        order_kind(CMD_MOVE_STACK, 205, (u32)BAG_SLOTS - 1, 4);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }

    /* Learning */
    say("research");
    order_kind(CMD_DISMANTLE, (u32)maxi(bag_slot(I_RELIC), 0), 0, 0);
    order_kind(CMD_RESEARCH, RS_BALLISTICS, 0, 0);
    order_kind(CMD_RESEARCH, RS_STEEL, 0, 0);               /* needs a station */
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_PRINT), 0), 0, 0);
    order_kind(CMD_RESEARCH, RS_SECRET, 0, 0);
    if (use_piece_at(made[P_STUDY], 1.6f)) {
        order_kind(CMD_DISMANTLE, (u32)maxi(bag_slot(I_RELIC), 0), 0, 0);
        order_kind(CMD_RESEARCH, RS_STEEL, 0, 0);
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    if (use_piece_at(made[P_BENCH], 1.6f) && OPEN_DEVICE(S) != NONE32) {
        order((sim_cmd){ .kind = CMD_CRAFT, .a = R_ROUND, .b = OPEN_DEVICE(S), .n = 3 });
        wait(220);
        take_all();
        order_kind(CMD_CLOSE, 0, 0, 0);
    }

    /* The bag */
    say("the bag");
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_MASK), 0), 0, 0);
    order_kind(CMD_QUICK_MOVE, 100 + WEAR_TORSO, 0, 0);
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_COAT), 0), 0, 0);
    order_kind(CMD_SORT_BAG, 0, 0, 0);
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_STEAK), 0), 0, 0);
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_WATER), 0), 0, 0);
    order_kind(CMD_DETACH_PART, (u32)maxi(bag_slot(I_AXE), 0), 1, 0);
    order_kind(CMD_ATTACH_PART, (u32)maxi(bag_slot(I_AXE), 0), (u32)maxi(bag_slot(I_HAFT), 0), 0);
    order_kind(CMD_REPAIR, (u32)maxi(bag_slot(I_TORCH), 0), 0, 0);
    order_kind(CMD_DROP_STACK, (u32)maxi(bag_slot(I_HIDE), 0), 0, 1);
    still(); IN.pitch = -1.1f; wait(60);
    order_kind(CMD_INTERACT, 0, 0, 0);                      /* picks it up again, or drinks nothing */
    order_kind(CMD_MOVE_STACK, 100 + WEAR_FACE, (u32)BAG_SLOTS - 2, 0);

    /* Hunting and being hunted */
    say("fighting");
    const vec3 field = on_ground(S, site.x - 22, site.z + 8);
    walk_to(field, 1, 2700, 0);
    const vec3 me = ME(S)->body.pos;
    for (int i = 0; i < 3; i++) creature_spawn(S, C_DEER, on_ground(S, me.x - 14 - (float)i * 2, me.z + 3 * (float)i), 0);
    if (hold(I_BOW, 3)) {
        const int deer = nearest_threat(40, 1);
        if (deer >= 0) {
            for (int i = 0; i < 70; i++) { face(v3_add(S->creatures[deer].body.pos, v3(0, 0.8f, 0))); IN.attack = 1; IN.aim = 1; step(); }
            IN.attack = 0; step();
        }
    }
    fight(240, 1, 0);
    for (int i = 0; i < 3; i++) creature_spawn(S, C_WOLF, on_ground(S, me.x + 18 + (float)i * 2, me.z - 16), 0);
    creature_spawn(S, C_BOAR, on_ground(S, me.x - 9, me.z - 12), 0);
    fight(900, 0, 0);
    creature_spawn(S, C_THUG, on_ground(S, me.x + 24, me.z + 20), 0);
    creature_spawn(S, C_GUNNER, on_ground(S, me.x + 28, me.z + 24), 0);
    creature_spawn(S, C_SCOUT, on_ground(S, me.x - 26, me.z + 18), 0);
    if (hold(I_GRENADE, 4)) {
        const int k = nearest_threat(45, 0);
        if (k >= 0) { face(v3_add(S->creatures[k].body.pos, v3(0, 4, 0))); IN.attack = 1; wait(3); still(); wait(20); }
    }
    if (hold(I_SPEAR, 5)) {
        const int k = nearest_threat(45, 0);
        if (k >= 0) { for (int i = 0; i < 40; i++) { face(v3_add(S->creatures[k].body.pos, v3(0, 1, 0))); IN.attack = IN.aim = 1; step(); } still(); wait(5); }
    }
    fight(1500, 0, 0);
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_BANDAGE), 0), 0, 0);
    loot_corpses(3);
    save_and_load();

    /* Night in the hut */
    say("sleeping");
    S->time += (double)((0.86f - day_fraction(S->time)) * DAY_SECONDS);
    if (door >= 0 && made[P_BED] >= 0) {
        through_door(1);
        shut_door();
        walk_to(v3(hut.x + 0.9f, 0, hut.z), 0.3f, 1500, 0);
        look_at(piece_middle(made[P_BED]));
        order_kind(CMD_INTERACT, 0, 0, 0);
        say(ME(S)->life.sleeping ? "asleep" : "no sleep");
        for (int i = 0; i < 1500 && ME(S)->life.sleeping; i++) step();
        order_kind(CMD_SLEEP, 0, 0, 0);
        wait(60);
        through_door(0);
    }

    /* They come for the base */
    say("the raid");
    S->time += (double)(2 * DAY_SECONDS);
    begin_raid(S, 22);
    for (int i = 0; i < 32000 && RAID_ACTIVE(S); i += 100) {
        if (ME(S)->life.dead) { wait(120); order_kind(CMD_RESPAWN, 0, 0, 0); say("back from the dead"); through_door(0); }
        fight(100, 0, 0);
    }
    say("raid %s, health %.0f", RAID_ACTIVE(S) ? "still on" : "over", (double)ME(S)->life.health);
    if (ME(S)->life.dead) { wait(60); order_kind(CMD_RESPAWN, 0, 0, 0); }
    through_door(0);
    loot_corpses(2);

    /* Dying far from home, and what is left of it */
    say("dying");
    const vec3 far_field = on_ground(S, site.x - 62, site.z + 12);
    walk_to(far_field, 1, 6000, 0);
    creature_spawn(S, C_KNIFER, on_ground(S, ME(S)->body.pos.x + 5, ME(S)->body.pos.z + 4), 0);
    still();
    for (int i = 0; i < 1500 && !ME(S)->life.dead; i++) step();
    if (!ME(S)->life.dead) say("still alive");
    const vec3 grave = ME(S)->body.pos;
    wait(120);
    order_kind(CMD_INTERACT, 0, 0, 0);                      /* the dead do nothing */
    for (int tries = 0; tries < 4; tries++) {
        if (ME(S)->life.dead) { order_kind(CMD_RESPAWN, 0, 0, 0); wait(30); }
        through_door(0);
        fight(300, 0, 20);
        if (walk_to(grave, 1.7f, 6000, 1)) break;
    }
    fight(300, 0, 20);
    for (int i = S->layout->loot_count; i < S->container_top && !ME(S)->life.dead; i++) {
        const container *k = &S->containers[i];
        if (!k->used || k->kind != 2 || k->owner != NONE32 || flat_dist(k->pos, ME(S)->body.pos) > 4) continue;
        walk_to(k->pos, 1.2f, 1500, 0);
        look_at(v3_add(k->pos, v3(0, 0.2f, 0)));
        order_kind(CMD_INTERACT, 0, 0, 0);
        if (OPEN_BOX(S) == (u32)i) { R->opened++; take_all(); } else say("the grave did not open");
        order_kind(CMD_CLOSE, 0, 0, 0);
    }
    for (int i = 0; i < 3 && ME(S)->life.health < 75 && bag_slot(I_BANDAGE) >= 0; i++) order_kind(CMD_USE_ITEM, (u32)bag_slot(I_BANDAGE), 0, 0);
    if (bag_slot(I_STEAK) >= 0) order_kind(CMD_USE_ITEM, (u32)bag_slot(I_STEAK), 0, 0);
    order_kind(CMD_USE_ITEM, (u32)maxi(bag_slot(I_COAT), 0), 0, 0);
    fight(300, 0, 0);

    /* Mending the base: what the hammer does */
    say("mending");
    int mended = 0;
    for (int i = 1; i < S->piece_top && mended < 3; i++) {
        const piece *q = &S->pieces[i];
        if (!q->used || q->hp >= C->pieces[q->def].hp * 0.99f || C->pieces[q->def].shape != SHAPE_PROP) continue;
        if (aim_piece(i, 1.8f)) { order_kind(CMD_REPAIR_PIECE, (u32)i, 0, 0); mended++; }
    }
    if (walls[1] >= 0) {                                    /* the wall on the yard side, from outside */
        walk_to(v3(hut.x, 0, hut.z + 4.2f), 0.4f, 3000, 0);
        look_at(piece_middle(walls[1]));
        if (MY_TARGET(S).kind == BODY_PIECE && MY_TARGET(S).index == (u32)walls[1]) {
            order_kind(CMD_REPAIR_PIECE, (u32)walls[1], 0, 0);
            order_kind(CMD_UPGRADE_PIECE, (u32)walls[1], 0, 0);
            order_kind(CMD_UPGRADE_PIECE, (u32)walls[1], 0, 0);     /* stone is the end of it */
        }
    }
    if (aim_piece(made[P_ALARM], 1.6f)) order_kind(CMD_UNLINK, S->pieces[made[P_ALARM]].device, 0, 0);
    if (aim_piece(made[P_LAMP], 1.6f)) order_kind(CMD_REMOVE_PIECE, (u32)made[P_LAMP], 0, 0);
    if (aim_piece(made[P_CHEST], 1.6f)) order_kind(CMD_REMOVE_PIECE, (u32)made[P_CHEST], 0, 0);   /* what was in it falls out */
    wait(60);
    still(); IN.pitch = -1.2f; wait(30);
    for (int i = 0; i < 3; i++) { order_kind(CMD_INTERACT, 0, 0, 0); wait(10); }

    /* The climate station */
    say("the core");
    walk_to(S->pieces[0].pos, 2.2f, 7500, 1);
    look_at(v3_add(S->pieces[0].pos, v3(0, 1.2f, 0)));
    order_kind(CMD_INTERACT, 0, 0, 0);
    order_kind(CMD_INTERACT, 0, 0, 0);
    wait(200);
    /* The end: a save at a checkpoint, and one more stretch played from it. tests/replay_v1.sav is that save, see old_save(). */
    wait((int)(EVERY - S->tick % EVERY) % EVERY);
    save_and_load();
    if (getenv("REPLAY_SAVE")) CHECK(sim_save(S, getenv("REPLAY_SAVE")) == 0, "cannot write the save");
    still();
    wait(EVERY);
}

static void play(run *r, u64 seed) {
    memset(r, 0, sizeof *r);
    R = r;
    S = make_world(seed);
    IN = (sim_input){ 0 };
    queued_n = 0;
    static const struct { int item, count, quality; } kit[] = { { I_LOG, 30, 50 }, { I_PLANK, 70, 50 }, { I_IRON, 12, 55 }, { I_STONE, 6, 50 }, { I_GUN, 1, 60 }, { I_ROUND, 60, 50 }, { I_BOW, 1, 50 },
        { I_ARROW, 12, 50 }, { I_SPEAR, 1, 50 }, { I_GRENADE, 2, 50 }, { I_MEAT, 5, 50 }, { I_WATER, 3, 50 }, { I_BANDAGE, 4, 50 }, { I_COAT, 1, 70 }, { I_MASK, 1, 70 }, { I_RELIC, 2, 50 },
        { I_PRINT, 1, 50 }, { I_PART1, 1, 50 } };
    for (size_t i = 0; i < COUNT(kit); i++) give(S, stack_make(C, kit[i].item, kit[i].count, kit[i].quality));
    script();
    sim_destroy(S);
    S = 0;
}

/* A save written by the first version of the format has to load as what it held and play on as recorded. The file is
 * from the first recording, before creatures of every number found their way around obstacles: what it holds never
 * changes (OLD_SAVE_DIGEST), how it plays on is recorded anew with the rules (replay_old_save_later). */
#define OLD_SAVE "tests/replay_v1.sav"
#define OLD_SAVE_TICK 26000u
#define OLD_SAVE_DIGEST 0xd7817364a1c79cd5ull
/* What a version 1 file could not know is filled in: its one player is number 0 and built everything, the dice
 * roll from the seed. Such a game can be opened to others and saved as it is then. */
static void old_save_shared(void) {
    char error[128] = "";
    int mine = 0, foreign = 0;
    for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used) { const int world = S->pieces[i].owner == NOBODY; mine += S->pieces[i].owner == 0 && S->pieces[i].base == 0; foreign += !world && S->pieces[i].owner != 0; }
    CHECK(S->player_top == 1 && S->players[0].used && S->players[0].online && !S->rules.online && !S->rules.pvp && !S->rules.raze, "one player in a game of their own");
    CHECK(S->secret == S->seed && mine >= 16 && foreign == 0 && S->bases[0].used, "%d pieces of player 0, %d of somebody else", mine, foreign);
    sim_go_online(S);
    CHECK(sim_player_add(S) == 1 && player_active(S, 1) && v3_dist(S->players[1].body.pos, S->players[0].body.pos) > 0.5f, "somebody joins the old game");
    int based = 0;
    for (int i = 0; i < S->piece_top; i++) based += S->pieces[i].used && S->pieces[i].owner == 0 && S->pieces[i].base < MAX_BASES && S->bases[S->pieces[i].base].used;
    CHECK(based == mine, "online, %d of %d pieces belong to a base", based, mine);
    const sim_input both[2] = { IN, { .move_z = -1 } };
    for (int t = 0; t < 120; t++) sim_tick(S, both, 2, 0, 0);
    const u64 hash = sim_hash(S);
    CHECK(sim_save(S, save_path) == 0, "cannot write %s", save_path);
    FILE *file = fopen(save_path, "rb");
    u8 start[8] = { 0 };
    if (file) { if (fread(start, 1, sizeof start, file) != sizeof start) start[4] = 0; fclose(file); }
    CHECK(start[4] == 4, "saved as version %d", start[4]);
    sim *again = make_world(4242);
    CHECK(sim_load(again, save_path, error, sizeof error) == 0 && sim_hash(again) == hash && again->player_top == 2 && again->rules.online, "the opened game, saved and loaded: %s", error);
    sim_destroy(again);
    for (int i = 0; i <= 3; i++) { char path[540]; snprintf(path, sizeof path, i ? "%s.%d" : "%s", save_path, i); unlink(path); }
}

static u64 old_save(void) {
    static run after;
    memset(&after, 0, sizeof after);
    R = &after;
    S = make_world(4242);
    IN = (sim_input){ 0 };
    queued_n = 0;
    char error[128] = "";
    u8 start[8] = { 0 };
    FILE *file = fopen(OLD_SAVE, "rb");
    if (file) { if (fread(start, 1, sizeof start, file) != sizeof start) start[4] = 0; fclose(file); }
    CHECK(start[4] == 1 && !start[5] && !start[6] && !start[7], "%s has to stay a version 1 file", OLD_SAVE);
    CHECK(sim_load(S, OLD_SAVE, error, sizeof error) == 0, "%s: %s", OLD_SAVE, error);
    CHECK(S->tick == OLD_SAVE_TICK && digest(S) == OLD_SAVE_DIGEST, "the old save loads as another game (tick %llu)", (unsigned long long)S->tick);
    still();
    IN.yaw = ME(S)->yaw; IN.pitch = ME(S)->pitch;           /* looking where the saved one looked */
    wait(EVERY);
    const u64 later = digest(S);
    old_save_shared();
    sim_destroy(S);
    S = 0;
    return later;
}

static int same(const run *a, const run *b) {
    if (a->count != b->count) return 0;
    for (int i = 0; i < a->count; i++) if (a->points[i].tick != b->points[i].tick || a->points[i].hash != b->points[i].hash || a->points[i].digest != b->points[i].digest) return 0;
    return 1;
}

int main(void) {
    logging = getenv("REPLAY_LOG") != 0;
    const int recording = getenv("REPLAY_RECORD") != 0;
    snprintf(save_path, sizeof save_path, "build/tests/replay-%d.sav", (int)getpid());
    make_content();
    static run first, second;
    static u64 parts[PART_COUNT];
    if (getenv("REPLAY_PARTS")) sim_lap = parts;
    play(&first, 4242);
    sim_lap = 0;
    if (getenv("REPLAY_TIME")) printf("replay: %u ticks, %.5f ms per tick\n", first.points[first.count - 1].tick, first.ms / (double)first.points[first.count - 1].tick);
    if (getenv("REPLAY_PARTS")) {
        static const char *const names[PART_COUNT] = { "orders", "players", "survival", "craft", "network", "build", "rooms", "nodes", "creatures", "combat", "items", "stamps" };
        u64 all = 0;
        for (int k = 0; k < PART_COUNT; k++) all += parts[k];
        printf("replay, where a tick goes:");
        for (int k = 0; k < PART_COUNT; k++) if (parts[k]) printf(" %s %.1f%%", names[k], 100.0 * (double)parts[k] / (double)all);
        printf("\n");
    }
    logging = 0;
    play(&second, 4242);
    for (int i = 0; i <= 3; i++) { char path[540]; snprintf(path, sizeof path, i ? "%s.%d" : "%s", save_path, i); unlink(path); }
    CHECK(same(&first, &second), "two runs in one process differ");
    const u64 old_later = getenv("REPLAY_SAVE") ? 0 : old_save();
    if (getenv("REPLAY_LOG")) { for (int i = 0; i < EV_COUNT; i++) fprintf(stderr, "%d:%d ", i, first.counts[i]); fprintf(stderr, "\nplaced %d opened %d refused %d\n", first.placed, first.opened, first.refused); }

    /* The script must really have done what it is there for */
    const int *n = first.counts;
    CHECK(first.placed >= 16, "%d pieces placed", first.placed);
    CHECK(first.opened >= 4, "%d containers opened", first.opened);
    CHECK(n[EV_CRAFTED] >= 20 && n[EV_RESEARCHED] == 3 && n[EV_NODE_GONE] >= 5 && n[EV_PICKUP] >= 20, "%d crafted, %d researched, %d nodes, %d pickups", n[EV_CRAFTED], n[EV_RESEARCHED], n[EV_NODE_GONE], n[EV_PICKUP]);
    CHECK(n[EV_SHOT] >= 20 && n[EV_HIT_CREATURE] >= 20 && n[EV_CREATURE_DIED] >= 6 && n[EV_PLAYER_HURT] >= 5, "%d shots, %d hits, %d kills, %d wounds", n[EV_SHOT], n[EV_HIT_CREATURE], n[EV_CREATURE_DIED], n[EV_PLAYER_HURT]);
    CHECK(n[EV_PLAYER_DIED] >= 1 && n[EV_RAID_START] == 1 && n[EV_RAID_END] == 1 && n[EV_OBJECTIVE] == 1, "%d deaths, %d raids begun, %d ended, %d repairs", n[EV_PLAYER_DIED], n[EV_RAID_START], n[EV_RAID_END], n[EV_OBJECTIVE]);
    CHECK(n[EV_DOOR] >= 4 && n[EV_SWITCH] >= 2 && n[EV_LINKED] == 4 && n[EV_EAT] >= 2 && n[EV_DRINK] >= 2 && n[EV_EXPLOSION] >= 1 && n[EV_JUMP] >= 1 && n[EV_PIECE_REMOVED] >= 2 && n[EV_PIECE_UPGRADED] >= 1,
          "%d doors, %d switches, %d links, %d meals, %d drinks, %d blasts", n[EV_DOOR], n[EV_SWITCH], n[EV_LINKED], n[EV_EAT], n[EV_DRINK], n[EV_EXPLOSION]);

    CHECK(refused_else == 0 && refused_dead <= 4, "the checks at the door refused an honest client: %d times, and %d times for being dead", refused_else, refused_dead);

    if (recording) {
        printf("/* Written by REPLAY_RECORD=1 build/tests/test_replay. Checkpoints of the recorded game in tests/test_replay.c. */\n");
        printf("static const struct { unsigned tick; unsigned long long digest; } replay_digest[] = {\n");
        for (int i = 0; i < first.count; i++) printf("    { %u, 0x%016llxull },\n", first.points[i].tick, (unsigned long long)first.points[i].digest);
        printf("};\n/* sim_hash follows the layout of the state: these change whenever a field is added. The digests above must not. */\n");
        printf("static const unsigned long long replay_hash[] = {\n");
        for (int i = 0; i < first.count; i++) printf("    0x%016llxull,\n", (unsigned long long)first.points[i].hash);
        printf("};\n/* The digest %d ticks after loading " OLD_SAVE " */\nstatic const unsigned long long replay_old_save_later = 0x%016llxull;\n", EVERY, (unsigned long long)old_later);
        return failures != 0;
    }
    const int expected = (int)COUNT(replay_digest);
    CHECK(first.count == expected && expected == (int)COUNT(replay_hash), "%d checkpoints, the recording has %d", first.count, expected);
    int digest_off = -1, hash_off = -1;
    for (int i = 0; i < mini(first.count, expected); i++) {
        if (digest_off < 0 && (first.points[i].tick != replay_digest[i].tick || first.points[i].digest != replay_digest[i].digest)) digest_off = i;
        if (hash_off < 0 && i < (int)COUNT(replay_hash) && first.points[i].hash != replay_hash[i]) hash_off = i;
    }
    CHECK(digest_off < 0, "the game differs from the recording from checkpoint %d on (tick %u, recorded tick %u)", digest_off, first.points[maxi(digest_off, 0)].tick, replay_digest[maxi(digest_off, 0)].tick);
    CHECK(hash_off < 0, "sim_hash differs from the recording from checkpoint %d on", hash_off);
    CHECK(getenv("REPLAY_SAVE") || old_later == replay_old_save_later, "the old save plays on differently");
    printf("replay: %d checkpoints over %u ticks, last digest %016llx, %s\n", first.count, first.points[first.count - 1].tick,
           (unsigned long long)first.points[first.count - 1].digest, failures ? "FAILED" : "ok");
    return failures != 0;
}
