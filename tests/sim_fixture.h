/* A tiny hand-made content table and world, so that rules are tested apart from the game's data. */
#pragma once
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>

static int g_failed;
#define CHECK(x) do { if (!(x)) { printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #x); g_failed++; } } while (0)

enum { M_WOOD, M_IRON, M_STEEL, M_FUR };
enum { I_LOG, I_IRON, I_STEEL, I_BLADE, I_HAFT, I_SPIKE, I_AXE, I_APPLE, I_COAT, I_MASK, I_PRINT, I_TORCH, I_RELIC, I_WATER, I_MOLD, I_PART1, I_ITEMS = I_PART1 + 5 };
enum { P_BENCH, P_FIRE, P_FORGE, P_STUDY, P_CORE, P_BED, P_CHEST, P_COUNT };
enum { R_BLADE, R_HAFT, R_AXE, R_SMELT, R_GREEDY, R_COUNT };

static content g_c;

static void name_item(int i, const char *id, item_kind kind, int material, int stack, float weight) {
    item_def *d = &g_c.items[i];
    snprintf(d->id, sizeof d->id, "%s", id);
    snprintf(d->name, sizeof d->name, "%s", id);
    d->kind = (u8)kind; d->material = (u8)material; d->stack_max = (u16)stack;
    d->wear = d->part = 0xff;
    d->ammo = d->teaches = NONE16;
    for (int k = 0; k < STAT_COUNT; k++) d->scale.v[k] = 1;
    for (int k = 0; k < 4; k++) d->salvage[k].item = NONE16;
    d->stats.v[STAT_weight] = weight;
}

static ingredient exact(int item, int count, int role) { return (ingredient){ .item = (u16)item, .count = (u16)count, .role = (u8)role }; }
static ingredient by_class(u32 classes, int count, int role) { return (ingredient){ .item = NONE16, .classes = classes, .count = (u16)count, .role = (u8)role }; }

static void fixture_content(void) {
    content *c = &g_c;
    memset(c, 0, sizeof *c);
    c->carry = 40; c->effort = 1;
    c->material_count = 4;
    c->materials[M_WOOD] = (material_def){ "wood", "Wood", 1u << MC_wood, 2, 6, 0.2f, 1.5f, 1.2f, 5 };
    c->materials[M_IRON] = (material_def){ "iron", "Iron", 1u << MC_metal, 5, 3, 6, 6, 7, 1 };
    c->materials[M_STEEL] = (material_def){ "steel", "Steel", 1u << MC_metal, 7.5f, 4, 5, 7, 7, 1 };
    c->materials[M_FUR] = (material_def){ "fur", "Fur", 1u << MC_leather, 1, 7, 0, 2, 1, 8 };
    c->model_count = 1;
    snprintf(c->models[0].id, sizeof c->models[0].id, "cube");
    c->models[0].box_count = 1; c->models[0].radius = 0.7f; c->models[0].height = 1;
    c->boxes[0] = (box){ { 0, 0.5f, 0 }, { 0.4f, 0.5f, 0.4f } }; c->box_count = 1;

    c->item_count = I_ITEMS;
    name_item(I_LOG, "log", ITEM_MATERIAL, M_WOOD, 50, 1);
    name_item(I_IRON, "iron", ITEM_MATERIAL, M_IRON, 50, 1);
    name_item(I_STEEL, "steel", ITEM_MATERIAL, M_STEEL, 50, 1);
    name_item(I_BLADE, "blade", ITEM_PART, 0xff, 5, 0.6f);
    c->items[I_BLADE].part = PART_HEAD; c->items[I_BLADE].damage_type = DMG_SLASH;
    c->items[I_BLADE].stats.v[STAT_damage] = 20; c->items[I_BLADE].stats.v[STAT_chop] = 2; c->items[I_BLADE].stats.v[STAT_durability] = 200;
    name_item(I_HAFT, "haft", ITEM_PART, 0xff, 5, 0.5f);
    c->items[I_HAFT].part = PART_HAFT; c->items[I_HAFT].stats.v[STAT_damage] = 2; c->items[I_HAFT].stats.v[STAT_durability] = 100; c->items[I_HAFT].scale.v[STAT_rate] = 1.2f;
    name_item(I_SPIKE, "spike", ITEM_PART, 0xff, 5, 0.2f);
    c->items[I_SPIKE].part = PART_MOD; c->items[I_SPIKE].stats.v[STAT_damage] = 5; c->items[I_SPIKE].scale.v[STAT_damage] = 1.5f;
    name_item(I_AXE, "axe", ITEM_TOOL, 0xff, 1, 0.1f);
    item_def *axe = &c->items[I_AXE];
    axe->attack = ATTACK_MELEE; axe->damage_type = DMG_SLASH;
    axe->stats.v[STAT_damage] = 5; axe->stats.v[STAT_rate] = 1; axe->stats.v[STAT_reach] = 2; axe->stats.v[STAT_durability] = 100;
    axe->slots[PART_HEAD] = axe->slots[PART_HAFT] = 2; axe->slots[PART_MOD] = 1;
    axe->salvage[0] = (amount){ I_IRON, 2 }; axe->insight = 7;
    name_item(I_APPLE, "apple", ITEM_CONSUMABLE, 0xff, 20, 0.2f);
    c->items[I_APPLE].food = 20; c->items[I_APPLE].spoil_hours = 24; c->items[I_APPLE].salvage[0] = (amount){ I_MOLD, 1 };
    name_item(I_COAT, "coat", ITEM_WEARABLE, M_FUR, 1, 2);
    c->items[I_COAT].wear = WEAR_TORSO; c->items[I_COAT].stats.v[STAT_cold] = 14; c->items[I_COAT].stats.v[STAT_armor] = 30;
    c->items[I_COAT].stats.v[STAT_durability] = 300; c->items[I_COAT].stats.v[STAT_carry] = 10;
    name_item(I_MASK, "mask", ITEM_WEARABLE, 0xff, 1, 0.3f);
    c->items[I_MASK].wear = WEAR_FACE; c->items[I_MASK].stats.v[STAT_toxin] = 60; c->items[I_MASK].stats.v[STAT_dust] = 60; c->items[I_MASK].stats.v[STAT_durability] = 50;
    name_item(I_PRINT, "print", ITEM_BLUEPRINT, 0xff, 1, 0); c->items[I_PRINT].teaches = 2;
    name_item(I_TORCH, "torch", ITEM_TOOL, 0xff, 1, 0.5f); c->items[I_TORCH].stats.v[STAT_light] = 8; c->items[I_TORCH].stats.v[STAT_durability] = 100;
    name_item(I_RELIC, "relic", ITEM_MISC, 0xff, 1, 1); c->items[I_RELIC].insight = 25;
    name_item(I_WATER, "water", ITEM_CONSUMABLE, 0xff, 5, 0.5f); c->items[I_WATER].drink = 40;
    name_item(I_MOLD, "mold", ITEM_MISC, 0xff, 50, 0.1f);
    for (int i = 0; i < 5; i++) { char id[32]; snprintf(id, sizeof id, "climate_part_%d", i + 1); name_item(I_PART1 + i, id, ITEM_MISC, 0xff, 1, 3); }

    c->research_count = 4;
    for (int i = 0; i < 4; i++) c->research[i] = (research_def){ .cost = 10 };
    c->research[1].era = ERA_SCRAP; c->research[1].prereq_count = 1; c->research[1].prereqs[0] = 0;
    c->research[2].era = ERA_STONE; c->research[2].blueprint_only = 1;
    c->research[3].era = ERA_INDUSTRIAL;

    c->recipe_count = R_COUNT;
    c->recipes[R_BLADE] = (recipe_def){ .id = "blade", .station = STATION_HAND, .research = NONE16, .input_count = 1, .inputs = { by_class(1u << MC_metal, 2, 1) }, .output_count = 1, .outputs = { { I_BLADE, 1 } }, .seconds = 1 };
    c->recipes[R_HAFT] = (recipe_def){ .id = "haft", .station = STATION_HAND, .research = NONE16, .input_count = 1, .inputs = { by_class(1u << MC_wood, 1, 1) }, .output_count = 1, .outputs = { { I_HAFT, 1 } }, .seconds = 0.5f };
    c->recipes[R_AXE] = (recipe_def){ .id = "axe", .station = STATION_WORKBENCH, .station_tier = 1, .research = NONE16, .input_count = 2, .assembles = 1,
                                      .inputs = { exact(I_BLADE, 1, 1), exact(I_HAFT, 1, 0) }, .output_count = 1, .outputs = { { I_AXE, 1 } }, .seconds = 1 };
    c->recipes[R_SMELT] = (recipe_def){ .id = "smelt", .station = STATION_FORGE, .station_tier = 1, .research = 1, .input_count = 1, .inputs = { exact(I_IRON, 2, 0) },
                                        .output_count = 1, .outputs = { { I_STEEL, 1 } }, .seconds = 2, .temperature = 900 };
    c->recipes[R_GREEDY] = (recipe_def){ .id = "greedy", .station = STATION_HAND, .research = NONE16, .input_count = 3,
                                         .inputs = { by_class(1u << MC_metal, 1, 1), by_class(1u << MC_metal, 1, 0), exact(I_IRON, 1, 0) }, .output_count = 1, .outputs = { { I_MOLD, 1 } }, .seconds = 1 };
    c->recipes[R_GREEDY].inputs[1].min_hardness = 7;

    c->piece_count = P_COUNT;
    for (int i = 0; i < P_COUNT; i++) c->pieces[i] = (piece_def){ .shape = SHAPE_PROP, .research = NONE16, .upgrade_to = NONE16, .hp = 200, .device = DEVICE_STATION, .slots = 8, .strength = 1, .load = 0.1f };
    c->pieces[P_BENCH].station = STATION_WORKBENCH; c->pieces[P_BENCH].station_tier = 2;
    c->pieces[P_FIRE].station = STATION_CAMPFIRE; c->pieces[P_FIRE].station_tier = 1; c->pieces[P_FIRE].max_temperature = 500; c->pieces[P_FIRE].heat = 3000;
    c->pieces[P_FORGE].station = STATION_FORGE; c->pieces[P_FORGE].station_tier = 1; c->pieces[P_FORGE].max_temperature = 1200;
    c->pieces[P_STUDY].station = STATION_RESEARCH; c->pieces[P_STUDY].station_tier = 1;
    c->pieces[P_CORE].device = DEVICE_CLIMATE_CORE; c->pieces[P_CORE].slots = 0; c->pieces[P_CORE].hp = 1e6f;
    c->pieces[P_BED].device = DEVICE_BED; c->pieces[P_BED].slots = 0;
    c->pieces[P_CHEST].device = DEVICE_CONTAINER; c->pieces[P_CHEST].slots = 16;

    c->node_count = 2;
    c->nodes[0] = (node_def){ .id = "tree", .name = "tree", .tool = TOOL_CHOP, .min_power = 1, .stump_model = NONE16, .hp = 10, .respawn_hours = 1, .min_scale = 1, .max_scale = 1,
                              .density = { 1, 1, 1, 1, 1 }, .min_height = -100, .max_height = 1000, .max_slope = 90, .grounds = 0xff, .yield = { { I_LOG, 1 } }, .finish = { { I_LOG, 5 } } };
    c->nodes[1] = c->nodes[0];
    snprintf(c->nodes[1].id, sizeof c->nodes[1].id, "bush");
    c->nodes[1].pickup = 1; c->nodes[1].min_power = 0; c->nodes[1].yield[0] = (amount){ I_APPLE, 3 }; c->nodes[1].finish[0].count = 0;
    c->loot_count = 1;
    c->loot[0] = (loot_def){ .id = "crate", .rolls_min = 3, .rolls_max = 6, .entry_count = 3, .entries = { { I_IRON, 1, 9, 2 }, { I_AXE, 1, 1, 1 }, { I_APPLE, 1, 4, 1 } } };
}

/* Flat ground at 20 m */
static sim *fixture_sim(u64 seed) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) exit(1);
    t->seed = seed;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = 20; t->splat[i] = 15u << 4 * GROUND_GRASS; t->biome[i] = BIOME_FOREST; }
    sim *s = sim_create_on(&g_c, seed, t);
    s->cheats.no_ai = 1;
    return s;
}

/* A finished piece with its device, without the building rules */
[[maybe_unused]] static u32 fixture_place(sim *s, int def, vec3 pos) {
    const u32 p = (u32)s->piece_top++;
    const int d = s->device_top++;
    const piece_def *pd = &s->c->pieces[def];
    s->pieces[p] = (piece){ .def = (u16)def, .used = 1, .on = 1, .device = (u16)d, .pos = pos, .hp = pd->hp, .stability = 1, .body = PHYS_NONE };
    s->devices[d] = (device){ .used = 1, .kind = pd->device, .piece = p, .container = NONE16, .power_net = NONE16, .water_net = NONE16, .target = NONE32, .temperature = 15 };
    if (pd->slots) {
        const int k = s->container_top++;
        s->containers[k] = (container){ .used = 1, .slots = pd->slots, .owner = p };
        for (int i = 0; i < CONTAINER_SLOTS; i++) s->containers[k].slot[i] = EMPTY_STACK;
        s->devices[d].container = (u16)k;
    }
    s->network_dirty = s->structure_dirty = s->rooms_dirty = 1;
    return (u32)d;
}

[[maybe_unused]] static void clear_bag(sim *s) { for (int i = 0; i < BAG_SLOTS; i++) s->players[0].bag[i] = EMPTY_STACK; }
[[maybe_unused]] static int have(const sim *s, int item) { return slots_count(s->players[0].bag, BAG_SLOTS, item); }
