/* Everything loaded from data/ .def files. Read-only once loaded. */
#pragma once
#include "core/base.h"
#include "phys/phys.h"

enum { NONE16 = 0xffff };
enum { MAX_ITEMS = 512, MAX_MATERIALS = 64, MAX_RECIPES = 512, MAX_RESEARCH = 160, MAX_PIECES_DEF = 256, MAX_CREATURE_DEFS = 32,
       MAX_NODE_DEFS = 96, MAX_LOOT_TABLES = 64, MAX_MODELS = 768, MAX_MODEL_BOXES = 3072 };

typedef enum era { ERA_STONE, ERA_SCRAP, ERA_INDUSTRIAL, ERA_ELECTRONIC, ERA_FUSION, ERA_COUNT } era;
extern const char *const era_names[ERA_COUNT];

/* model NAME { box cx cy cz hx hy hz ... } in common/data/models.def. Every mesh in the game pak has a line there. */
typedef struct model_def { char id[40]; u16 box_first, box_count; float radius, height; u8 lies; /* on the ground as it slopes: wrecks, barriers */ } model_def;

/* --- materials: what things are made of --- */
#define MATERIAL_CLASSES(X) X(wood) X(stone) X(metal) X(fiber) X(leather) X(polymer) X(ceramic) X(composite) X(bone) X(glass) X(circuit) X(fuel) X(organic) X(chemical)
enum { 
#define X(n) MC_##n,
    MATERIAL_CLASSES(X)
#undef X
    MC_COUNT };
extern const char *const material_class_names[MC_COUNT];

typedef struct material_def {
    char id[32], name[40];
    u32 classes;             /* bit per MC_* */
    float hardness, flexibility, conductivity, heat_resist, density, insulation; /* all 0..10 */
    float color[3];          /* linear tint for things made from it */
} material_def;

/* --- items --- */
typedef enum item_kind { ITEM_MATERIAL, ITEM_COMPONENT, ITEM_PART, ITEM_TOOL, ITEM_WEAPON, ITEM_WEARABLE, ITEM_CONSUMABLE,
                         ITEM_AMMO, ITEM_BLUEPRINT, ITEM_MISC, ITEM_KIND_COUNT } item_kind;
extern const char *const item_kind_names[ITEM_KIND_COUNT];
typedef enum wear_slot { WEAR_HEAD, WEAR_FACE, WEAR_TORSO, WEAR_HANDS, WEAR_LEGS, WEAR_FEET, WEAR_BACK, WEAR_COUNT } wear_slot;
extern const char *const wear_slot_names[WEAR_COUNT];
typedef enum part_slot { PART_HEAD, PART_HAFT, PART_GRIP, PART_BARREL, PART_RECEIVER, PART_CELL, PART_OPTIC, PART_MOD, PART_SLOT_COUNT } part_slot;
extern const char *const part_slot_names[PART_SLOT_COUNT];
typedef enum damage_type { DMG_BLUNT, DMG_SLASH, DMG_PIERCE, DMG_BULLET, DMG_ENERGY, DMG_FIRE, DMG_SHOCK, DMG_EXPLOSIVE, DMG_COUNT } damage_type;
extern const char *const damage_names[DMG_COUNT];
typedef enum attack_kind { ATTACK_NONE, ATTACK_MELEE, ATTACK_BOW, ATTACK_GUN, ATTACK_BEAM, ATTACK_THROW } attack_kind;
typedef enum tool_kind { TOOL_CHOP, TOOL_MINE, TOOL_CUT, TOOL_DIG, TOOL_HAMMER, TOOL_WIRE, TOOL_KIND_COUNT } tool_kind;
extern const char *const tool_names[TOOL_KIND_COUNT];

/* Base numbers on the item, then multiplied and added to by material, quality and parts. */
#define ITEM_STATS(X) \
    X(damage) X(rate) X(reach) X(range) X(velocity) X(spread) X(recoil) X(magazine) X(reload) X(pellets) X(energy_use) X(penetration) X(blast) X(noise) \
    X(chop) X(mine) X(cut) X(dig) X(hammer) \
    X(armor) X(cold) X(heat) X(water) X(dust) X(toxin) X(radiation) X(carry) X(speed) X(light) X(zoom) \
    X(durability) X(weight)
enum {
#define X(n) STAT_##n,
    ITEM_STATS(X)
#undef X
    STAT_COUNT };
extern const char *const stat_names[STAT_COUNT];
typedef struct item_stats { float v[STAT_COUNT]; } item_stats;

typedef struct amount { u16 item, count; } amount;

typedef struct item_def {
    char id[32], name[48], desc[160];
    u8 kind, era, wear, part;           /* wear and part: slot or 0xff */
    u8 attack, damage_type, material, pad; /* material: index or 0xff when the crafter picks it */
    u16 stack_max, model;               /* model: index into models */
    u16 ammo;                           /* item this weapon fires, NONE16 = none or cell powered */
    u16 teaches;                        /* blueprint: research index */
    u16 fills; u16 holds;               /* a vessel: what open water puts into the bag, and how many of those each one carries */
    u16 insight;                        /* research points when dismantled the first time */
    u16 start;                          /* so many of it a newcomer has in the bag */
    u8 slots[PART_SLOT_COUNT];          /* modular weapon: 0 no such slot, 1 optional, 2 required */
    item_stats stats;                   /* parts: flat additions; `scale` multiplies */
    item_stats scale;                   /* parts: multipliers, 1 where unset */
    float fuel;                         /* seconds of burning at 1 unit of heat */
    float food, drink, heal, stamina, warmth, cure_toxin, cure_radiation, cure_infection, stop_bleeding, splint, spoil_hours;
    amount salvage[4];
    float icon_color[3]; char glyph[8]; /* fallback icon */
} item_def;

/* --- recipes --- */
typedef enum station_kind { STATION_HAND, STATION_WORKBENCH, STATION_CAMPFIRE, STATION_KILN, STATION_FORGE, STATION_TANNERY, STATION_LOOM, STATION_CRUSHER,
                            STATION_ARC_FURNACE, STATION_MACHINE_SHOP, STATION_CHEM_LAB, STATION_ELECTRONICS, STATION_FABRICATOR, STATION_ASSEMBLER,
                            STATION_RESEARCH, STATION_COUNT } station_kind;
extern const char *const station_names[STATION_COUNT];
typedef enum skill_kind { SKILL_CRAFTING, SKILL_SMITHING, SKILL_CHEMISTRY, SKILL_ELECTRONICS, SKILL_COOKING, SKILL_GATHERING, SKILL_COMBAT, SKILL_BUILDING, SKILL_COUNT } skill_kind;
extern const char *const skill_names[SKILL_COUNT];

typedef struct ingredient {
    u16 item;                           /* exact item, or NONE16 to match by class */
    u16 count;
    u32 classes;                        /* any of these bits */
    float min_hardness, min_flexibility, min_conductivity, min_heat_resist, min_insulation;
    u8 role;                            /* 1 = decides the result's material */
} ingredient;

typedef struct recipe_def {
    char id[40], name[48];
    u8 station, station_tier, skill, input_count, output_count;
    u8 assembles;                       /* 1: inputs are parts that stay attached to the result */
    u16 research;                       /* NONE16 = known from the start */
    ingredient inputs[6];
    amount outputs[3];
    float seconds, temperature, power;  /* station must reach temperature (Celsius); power in watts while running */
} recipe_def;

typedef struct research_def {
    char id[32], name[48], desc[160];
    u8 era, prereq_count, blueprint_only, column;  /* column: lane in the tree, 0..7 */
    u16 cost;
    u16 prereqs[4];
} research_def;

/* --- building pieces and devices --- */
typedef enum piece_shape { SHAPE_FOUNDATION, SHAPE_FLOOR, SHAPE_WALL, SHAPE_DOORWAY, SHAPE_WINDOW, SHAPE_DOOR, SHAPE_ROOF, SHAPE_STAIRS, SHAPE_PILLAR,
                           SHAPE_HALF_WALL, SHAPE_FENCE, SHAPE_PROP, SHAPE_COUNT } piece_shape;
extern const char *const shape_names[SHAPE_COUNT];
typedef enum device_kind { DEVICE_NONE, DEVICE_SOLAR, DEVICE_WIND, DEVICE_GENERATOR, DEVICE_REACTOR, DEVICE_BATTERY, DEVICE_LIGHT, DEVICE_HEATER, DEVICE_COOLER,
                           DEVICE_PUMP, DEVICE_RAIN_COLLECTOR, DEVICE_TANK, DEVICE_PURIFIER, DEVICE_AIR_FILTER, DEVICE_TURRET, DEVICE_STATION, DEVICE_CONTAINER,
                           DEVICE_CONVEYOR, DEVICE_SORTER, DEVICE_SWITCH, DEVICE_BED, DEVICE_FARM_PLOT, DEVICE_ALARM, DEVICE_SHIELD, DEVICE_CLIMATE_CORE, DEVICE_COUNT } device_kind;
extern const char *const device_names[DEVICE_COUNT];

typedef struct piece_def {
    char id[40], name[48], desc[160];
    u8 shape, tier, category, device;   /* tier 0 wood 1 scrap 2 concrete 3 composite. category: 0 structure 1 production 2 power 3 water 4 storage 5 defence 6 comfort */
    u8 airtight, needs_ground, needs_support, slots;   /* slots: container size */
    u8 station, station_tier;
    u16 research, model, upgrade_to;    /* upgrade_to: piece index */
    amount cost[5]; u8 cost_count;
    float hp, load, strength;           /* stability: weight it adds, support it can pass on */
    float resist[DMG_COUNT];            /* 0..1 damage ignored */
    float weather_resist;
    float power, power_store;           /* W: + makes, - uses. Wh stored */
    float water, water_store;           /* litres per minute: + makes, - uses */
    float heat, max_temperature, light_radius; float light_color[3];
    float range, noise, item_rate;      /* turret or shield range; conveyor items per second */
} piece_def;

/* --- creatures, resource nodes, loot --- */
typedef enum creature_mind { MIND_PREY, MIND_PREDATOR, MIND_TERRITORIAL, MIND_HUMAN, MIND_DRONE } creature_mind;
typedef struct creature_def {
    char id[32], name[48];
    u8 mind, damage_type, attack, flying;
    u16 model, weapon_model, loot;      /* loot: table index, dropped on death */
    u32 biomes;                         /* bit per biome */
    float hp, speed, run_speed, damage, attack_rate, attack_range, sight, hearing, radius, height, scale;
    float resist[DMG_COUNT];
    float group, density, raid_cost, night_factor; /* density: per km2 */
    float bleed, infect, poison;        /* chance per hit */
    float length;                       /* from its middle to its nose. 0: no further than its radius */
    float raid_from;                    /* takes part in raids of this strength and more */
    u8 from_day;                        /* before that day it keeps to its regions and far from the start, see too_early */
    float savanna[2];                   /* in the savanna: the share of `density` that lives there, and its from_day. 0: as elsewhere */
    float tint[3];
} creature_def;

typedef struct node_def {
    char id[32], name[48];
    u8 tool; u8 min_power; u16 model, stump_model;
    float hp, respawn_hours; float density[BIOME_COUNT]; /* per hectare */
    float min_height, max_height, max_slope, min_scale, max_scale;
    u32 grounds;                        /* bit per ground layer it grows on */
    u8 pickup;                          /* 1: taken whole by hand */
    u8 branches;                        /* 1: hands break the first of `finish` off, one by one */
    u8 scan;                            /* 1: the resource scanner shows it */
    amount yield[4]; amount finish[3];  /* per hit at power 1, and on depletion */
} node_def;

typedef struct loot_entry { u16 item; u16 min, max; float weight; } loot_entry;
typedef struct loot_def { char id[32]; u16 model; u8 rolls_min, rolls_max, entry_count; loot_entry entries[16]; } loot_def;

#define CARRY_BASE 200.0f              /* the timber and stone of a small base */
#define EFFORT 0.5f                    /* sprinting, swimming, blows and jumps take half of what they took: twice the breath */
typedef struct content {
    material_def materials[MAX_MATERIALS]; int material_count;
    model_def models[MAX_MODELS]; int model_count;
    box boxes[MAX_MODEL_BOXES]; int box_count;
    item_def items[MAX_ITEMS]; int item_count;
    recipe_def recipes[MAX_RECIPES]; int recipe_count;
    research_def research[MAX_RESEARCH]; int research_count;
    piece_def pieces[MAX_PIECES_DEF]; int piece_count;
    creature_def creatures[MAX_CREATURE_DEFS]; int creature_count;
    node_def nodes[MAX_NODE_DEFS]; int node_count;
    loot_def loot[MAX_LOOT_TABLES]; int loot_count;
    float carry;                           /* kg anybody carries without a pack. 0: CARRY_BASE */
    float effort;                          /* share of the stamina an exertion costs by the rules. 0: EFFORT */
    char error[256];
} content;

static inline float content_carry(const content *c) { return c->carry > 0 ? c->carry : CARRY_BASE; }
static inline float content_effort(const content *c) { return c->effort > 0 ? c->effort : EFFORT; }
int content_load(content *c, const char *data_dir);        /* reads every known file. 0 or -1 with error set */
int content_validate(const content *c, void (*report)(const char *line)); /* number of problems: cycles, unreachable items... */
int content_find_item(const content *c, const char *id);   /* index or -1, all of these */
int content_find_material(const content *c, const char *id);
int content_find_model(const content *c, const char *id);
int content_find_recipe(const content *c, const char *id);
int content_find_research(const content *c, const char *id);
int content_find_piece(const content *c, const char *id);
int content_find_creature(const content *c, const char *id);
int content_find_node(const content *c, const char *id);
int content_find_loot(const content *c, const char *id);
