/* Loads data/ .def files into `content`. Ids are registered for every file first, so files may refer to each other freely. */
#include "sim/content.h"
#include "core/def.h"
#include <stdio.h>

const char *const era_names[ERA_COUNT] = { "stone", "scrap", "industrial", "electronic", "fusion" };
const char *const material_class_names[MC_COUNT] = {
#define X(n) #n,
    MATERIAL_CLASSES(X)
#undef X
};
const char *const item_kind_names[ITEM_KIND_COUNT] = { "material", "component", "part", "tool", "weapon", "wearable", "consumable", "ammo", "blueprint", "misc" };
const char *const wear_slot_names[WEAR_COUNT] = { "head", "face", "torso", "hands", "legs", "feet", "back" };
const char *const part_slot_names[PART_SLOT_COUNT] = { "head", "haft", "grip", "barrel", "receiver", "cell", "optic", "mod" };
const char *const damage_names[DMG_COUNT] = { "blunt", "slash", "pierce", "bullet", "energy", "fire", "shock", "explosive" };
const char *const tool_names[TOOL_KIND_COUNT] = { "chop", "mine", "cut", "dig", "hammer", "wire" };
const char *const stat_names[STAT_COUNT] = {
#define X(n) #n,
    ITEM_STATS(X)
#undef X
};
const char *const station_names[STATION_COUNT] = { "hand", "workbench", "campfire", "kiln", "forge", "tannery", "loom", "crusher", "arc_furnace",
    "machine_shop", "chem_lab", "electronics", "fabricator", "assembler", "research" };
const char *const skill_names[SKILL_COUNT] = { "crafting", "smithing", "chemistry", "electronics", "cooking", "gathering", "combat", "building" };
const char *const shape_names[SHAPE_COUNT] = { "foundation", "floor", "wall", "doorway", "window", "door", "roof", "stairs", "pillar", "half_wall", "fence", "prop" };
const char *const device_names[DEVICE_COUNT] = { "none", "solar", "wind", "generator", "reactor", "battery", "light", "heater", "cooler", "pump",
    "rain_collector", "tank", "purifier", "air_filter", "turret", "station", "container", "conveyor", "sorter", "switch", "bed", "farm_plot",
    "alarm", "shield", "climate_core" };

/* Names used only in the files */
static const char *const attack_ids[] = { "none", "melee", "bow", "gun", "beam", "throw" };
static const char *const mind_ids[] = { "prey", "predator", "territorial", "human", "drone" };
static const char *const tier_ids[] = { "wood", "scrap", "concrete", "composite" };
static const char *const category_ids[] = { "structure", "production", "power", "water", "storage", "defence", "comfort" };
static const char *const biome_ids[] = { "coast", "desert", "forest", "highland", "marsh", "savanna" };
static const char *const ground_ids[] = { "sand", "dust", "grass", "forest", "rock", "snow", "mud", "rubble" };
static const char *const need_ids[] = { "none", "optional", "required" };
static const char *const minimum_ids[] = { "hardness", "flexibility", "conductivity", "heat_resist", "insulation" };
static_assert(COUNT(biome_ids) == BIOME_COUNT && COUNT(ground_ids) == GROUND_COUNT);

typedef enum def_type { KIND_MATERIAL, KIND_MODEL, KIND_ITEM, KIND_RESEARCH, KIND_RECIPE, KIND_PIECE, KIND_LOOT, KIND_CREATURE, KIND_NODE, KIND_TYPES } def_type;

typedef struct loader {
    content *c;
    const def_file *file;
    const def_block *block;
    const def_key *key;
} loader;

typedef enum field_type { F_TEXT, F_FLOAT, F_FLOAT_MORE, F_U8, F_U16, F_NAME8, F_MASK, F_REF8, F_REF16 } field_type;
typedef struct field {
    const char *name;
    u8 type;
    size_t offset;
    int size;                      /* text: bytes. numbers: how many. names: how many exist. refs: def_type */
    const char *const *names;
    float lo, hi;
} field;

#define TEXT(T, m) { #m, F_TEXT, offsetof(T, m), sizeof(((T *)0)->m), 0, 0, 0 }
#define FLOAT(T, m, lo, hi) { #m, F_FLOAT, offsetof(T, m), 1, 0, lo, hi }
#define FLOATS(T, key, m, n, lo, hi) { key, F_FLOAT, offsetof(T, m), n, 0, lo, hi }
/* A list that has grown by one: files of before leave the last value out, and it is 0 */
#define FLOATS_MORE(T, key, m, n, lo, hi) { key, F_FLOAT_MORE, offsetof(T, m), n, 0, lo, hi }
#define INT8(T, m, lo, hi) { #m, F_U8, offsetof(T, m), 1, 0, lo, hi }
#define INT16(T, key, m, lo, hi) { key, F_U16, offsetof(T, m), 1, 0, lo, hi }
#define NAME(T, key, m, list, n) { key, F_NAME8, offsetof(T, m), n, list, 0, 0 }
#define MASK(T, key, m, list, n) { key, F_MASK, offsetof(T, m), n, list, 0, 0 }
#define REF(T, m, kind) { #m, F_REF16, offsetof(T, m), kind, 0, 0, 0 }

static const field material_fields[] = {
    TEXT(material_def, name),
    MASK(material_def, "class", classes, material_class_names, MC_COUNT),
    FLOAT(material_def, hardness, 0, 10), FLOAT(material_def, flexibility, 0, 10), FLOAT(material_def, conductivity, 0, 10),
    FLOAT(material_def, heat_resist, 0, 10), FLOAT(material_def, density, 0, 10), FLOAT(material_def, insulation, 0, 10),
    FLOATS(material_def, "color", color, 3, 0, 1), { 0 } };

static const field item_fields[] = {
    TEXT(item_def, name), TEXT(item_def, desc), TEXT(item_def, glyph),
    NAME(item_def, "kind", kind, item_kind_names, ITEM_KIND_COUNT), NAME(item_def, "era", era, era_names, ERA_COUNT),
    NAME(item_def, "wear", wear, wear_slot_names, WEAR_COUNT), NAME(item_def, "part", part, part_slot_names, PART_SLOT_COUNT),
    NAME(item_def, "attack", attack, attack_ids, COUNT(attack_ids)), NAME(item_def, "damage_type", damage_type, damage_names, DMG_COUNT),
    { "material", F_REF8, offsetof(item_def, material), KIND_MATERIAL, 0, 0, 0 },
    INT16(item_def, "stack", stack_max, 1, 1000), INT16(item_def, "insight", insight, 0, 1000), INT16(item_def, "start", start, 0, 1000),
    REF(item_def, model, KIND_MODEL), REF(item_def, ammo, KIND_ITEM), REF(item_def, teaches, KIND_RESEARCH), REF(item_def, fills, KIND_ITEM), INT16(item_def, "holds", holds, 0, 100),
    FLOAT(item_def, fuel, 0, 1e5f), FLOAT(item_def, food, -100, 100), FLOAT(item_def, drink, -100, 100), FLOAT(item_def, heal, -100, 100),
    FLOAT(item_def, stamina, -100, 100), FLOAT(item_def, warmth, -20, 20), FLOAT(item_def, cure_toxin, -100, 100), FLOAT(item_def, cure_radiation, -100, 100),
    FLOAT(item_def, cure_infection, -100, 100), FLOAT(item_def, stop_bleeding, 0, 100), FLOAT(item_def, splint, 0, 1), FLOAT(item_def, spoil_hours, 0, 1e5f),
    FLOATS(item_def, "color", icon_color, 3, 0, 1),
#define X(n) { #n, F_FLOAT, offsetof(item_def, stats.v[STAT_##n]), 1, 0, -65535, 65535 },
    ITEM_STATS(X)
#undef X
    { 0 } };

static const field recipe_fields[] = {
    TEXT(recipe_def, name), NAME(recipe_def, "skill", skill, skill_names, SKILL_COUNT), INT8(recipe_def, assembles, 0, 1),
    REF(recipe_def, research, KIND_RESEARCH), FLOAT(recipe_def, seconds, 0.1f, 3600), FLOAT(recipe_def, temperature, 0, 5000), FLOAT(recipe_def, power, 0, 1e5f), { 0 } };

static const field research_fields[] = {
    TEXT(research_def, name), TEXT(research_def, desc), NAME(research_def, "era", era, era_names, ERA_COUNT),
    INT8(research_def, column, 0, 7), INT8(research_def, blueprint_only, 0, 1), INT16(research_def, "cost", cost, 1, 10000), { 0 } };

static const field piece_fields[] = {
    TEXT(piece_def, name), TEXT(piece_def, desc),
    NAME(piece_def, "shape", shape, shape_names, SHAPE_COUNT), NAME(piece_def, "tier", tier, tier_ids, COUNT(tier_ids)),
    NAME(piece_def, "category", category, category_ids, COUNT(category_ids)), NAME(piece_def, "device", device, device_names, DEVICE_COUNT),
    INT8(piece_def, airtight, 0, 1), INT8(piece_def, needs_ground, 0, 1), INT8(piece_def, needs_support, 0, 1), INT8(piece_def, slots, 0, 32),
    REF(piece_def, research, KIND_RESEARCH), REF(piece_def, model, KIND_MODEL), REF(piece_def, upgrade_to, KIND_PIECE),
    FLOAT(piece_def, hp, 1, 1e6f), FLOAT(piece_def, load, 0, 1000), FLOAT(piece_def, strength, 0, 1000), FLOAT(piece_def, weather_resist, 0, 1),
    FLOAT(piece_def, power, -1e6f, 1e6f), FLOAT(piece_def, power_store, 0, 1e6f), FLOAT(piece_def, water, -1000, 1000), FLOAT(piece_def, water_store, 0, 1e5f),
    FLOAT(piece_def, heat, -1e5f, 1e5f), FLOAT(piece_def, max_temperature, 0, 5000), FLOAT(piece_def, light_radius, 0, 100),
    FLOATS(piece_def, "light_color", light_color, 3, 0, 1), FLOAT(piece_def, range, 0, 500), FLOAT(piece_def, noise, 0, 500), FLOAT(piece_def, item_rate, 0, 100), { 0 } };

static const field loot_fields[] = { REF(loot_def, model, KIND_MODEL), { 0 } };

static const field creature_fields[] = {
    TEXT(creature_def, name), NAME(creature_def, "mind", mind, mind_ids, COUNT(mind_ids)), NAME(creature_def, "damage_type", damage_type, damage_names, DMG_COUNT),
    NAME(creature_def, "attack", attack, attack_ids, COUNT(attack_ids)), INT8(creature_def, flying, 0, 1),
    REF(creature_def, model, KIND_MODEL), REF(creature_def, weapon_model, KIND_MODEL), REF(creature_def, loot, KIND_LOOT),
    MASK(creature_def, "biomes", biomes, biome_ids, BIOME_COUNT),
    FLOAT(creature_def, hp, 1, 1e5f), FLOAT(creature_def, speed, 0, 30), FLOAT(creature_def, run_speed, 0, 30), FLOAT(creature_def, damage, 0, 1000),
    FLOAT(creature_def, attack_rate, 0.05f, 20), FLOAT(creature_def, attack_range, 0.5f, 200), FLOAT(creature_def, sight, 1, 300), FLOAT(creature_def, hearing, 0, 300),
    FLOAT(creature_def, radius, 0.1f, 5), FLOAT(creature_def, height, 0.1f, 10), FLOAT(creature_def, scale, 0.1f, 10), FLOAT(creature_def, group, 1, 20),
    FLOAT(creature_def, length, 0, 5), INT8(creature_def, from_day, 0, 100), FLOATS(creature_def, "savanna", savanna, 2, 0, 100),
    FLOAT(creature_def, density, 0, 100), FLOAT(creature_def, raid_cost, 0, 1000), FLOAT(creature_def, raid_from, 0, 1000), FLOAT(creature_def, night_factor, 0, 10),
    FLOAT(creature_def, bleed, 0, 1), FLOAT(creature_def, infect, 0, 1), FLOAT(creature_def, poison, 0, 1), FLOATS(creature_def, "tint", tint, 3, 0, 4), { 0 } };

static const field node_fields[] = {
    TEXT(node_def, name), NAME(node_def, "tool", tool, tool_names, TOOL_KIND_COUNT), INT8(node_def, min_power, 0, 255), INT8(node_def, pickup, 0, 1), INT8(node_def, branches, 0, 1), INT8(node_def, scan, 0, 1),
    REF(node_def, model, KIND_MODEL), REF(node_def, stump_model, KIND_MODEL), FLOAT(node_def, hp, 0.1f, 1e5f), FLOAT(node_def, respawn_hours, 0, 1e5f),
    FLOATS_MORE(node_def, "density", density[0], BIOME_COUNT, 0, 50), FLOAT(node_def, min_height, -500, 2000), FLOAT(node_def, max_height, -500, 2000),
    FLOAT(node_def, max_slope, 0, 90), FLOAT(node_def, min_scale, 0.1f, 10), FLOAT(node_def, max_scale, 0.1f, 10),
    MASK(node_def, "grounds", grounds, ground_ids, GROUND_COUNT), { 0 } };

__attribute__((format(printf, 2, 3)))
static int fail(loader *l, const char *fmt, ...) {
    char text[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    snprintf(l->c->error, sizeof l->c->error, "%.80s:%d: %s", l->file->path, l->key ? l->key->line : l->block->line, text);
    return -1;
}

static int find_name(const char *const *names, int count, const char *text) {
    for (int i = 0; i < count; i++)
        if (!strcmp(names[i], text)) return i;
    return -1;
}

static int find_ref(const content *c, def_type kind, const char *id) {
    switch (kind) {
    case KIND_MATERIAL: return content_find_material(c, id);
    case KIND_MODEL: return content_find_model(c, id);
    case KIND_ITEM: return content_find_item(c, id);
    case KIND_RESEARCH: return content_find_research(c, id);
    case KIND_RECIPE: return content_find_recipe(c, id);
    case KIND_PIECE: return content_find_piece(c, id);
    case KIND_LOOT: return content_find_loot(c, id);
    case KIND_CREATURE: return content_find_creature(c, id);
    case KIND_NODE: return content_find_node(c, id);
    default: return -1;
    }
}

static int number(loader *l, const char *text, float lo, float hi, float *out) {
    if (!def_num_ok(text, out)) return fail(l, "%.40s: '%.40s' is not a number", l->key->name, text);
    if (*out < lo || *out > hi) return fail(l, "%.40s: %.40s is outside %g..%g", l->key->name, text, (double)lo, (double)hi);
    return 0;
}

static int integer(loader *l, const char *text, int lo, int hi, u16 *out) {
    float v;
    if (number(l, text, (float)lo, (float)hi, &v)) return -1;
    if (v != floorf(v)) return fail(l, "%.40s: '%.40s' is not a whole number", l->key->name, text);
    *out = (u16)v;
    return 0;
}

static int reference(loader *l, def_type kind, const char *id, u16 *out);

/* `key ITEM COUNT` into the first free entry */
static int add_amount(loader *l, amount *list, int max) {
    const def_key *const k = l->key;
    if (k->count != 2) return fail(l, "%s needs an item and a count", k->name);
    for (int i = 0; i < max; i++)
        if (!list[i].count) return reference(l, KIND_ITEM, k->value[0], &list[i].item) || integer(l, k->value[1], 1, 10000, &list[i].count) ? -1 : 0;
    return fail(l, "more than %d %s lines", max, k->name);
}

static int resist(loader *l, float out[DMG_COUNT]) {
    const def_key *const k = l->key;
    if (!k->count || k->count % 2) return fail(l, "resist needs pairs of damage type and share");
    for (int i = 0; i < k->count; i += 2) {
        const int type = find_name(damage_names, DMG_COUNT, k->value[i]);
        if (type < 0) return fail(l, "unknown damage type '%.40s'", k->value[i]);
        if (number(l, k->value[i + 1], 0, 1, &out[type])) return -1;
    }
    return 0;
}

static int read_field(loader *l, const field *f, void *object) {
    char *const at = (char *)object + f->offset;
    const def_key *const k = l->key;
    const int wanted = f->type == F_FLOAT || f->type == F_FLOAT_MORE ? f->size : 1;
    if (f->type == F_MASK ? !k->count : k->count != wanted && !(f->type == F_FLOAT_MORE && k->count == wanted - 1)) return fail(l, "%s needs %d value%s", k->name, wanted, wanted == 1 ? "" : "s");
    const char *const text = k->value[0];
    u16 v = 0;
    switch ((field_type)f->type) {
    case F_TEXT:
        if (strlen(text) >= (size_t)f->size) return fail(l, "%s is longer than %d bytes", k->name, f->size - 1);
        strcpy(at, text);
        return 0;
    case F_FLOAT: case F_FLOAT_MORE:
        for (int i = 0; i < f->size; i++) {
            if (i >= k->count) ((float *)at)[i] = 0;
            else if (number(l, k->value[i], f->lo, f->hi, (float *)at + i)) return -1;
        }
        return 0;
    case F_U8:
        if (integer(l, text, (int)f->lo, (int)f->hi, &v)) return -1;
        *(u8 *)at = (u8)v;
        return 0;
    case F_U16: return integer(l, text, (int)f->lo, (int)f->hi, (u16 *)at);
    case F_NAME8: {
        const int i = find_name(f->names, f->size, text);
        if (i < 0) return fail(l, "unknown %s '%.40s'", k->name, text);
        *(u8 *)at = (u8)i;
        return 0;
    }
    case F_MASK:
        for (int n = 0; n < k->count; n++) {
            const int i = find_name(f->names, f->size, k->value[n]);
            if (i < 0) return fail(l, "unknown %s '%.40s'", k->name, k->value[n]);
            *(u32 *)at |= 1u << i;
        }
        return 0;
    case F_REF8:
        if (reference(l, (def_type)f->size, text, &v)) return -1;
        *(u8 *)at = (u8)v;
        return 0;
    case F_REF16: return reference(l, (def_type)f->size, text, (u16 *)at);
    }
    return -1;
}

/* --- keys that need more than a field. 1 handled, 0 unknown, -1 failed --- */

static int item_key(loader *l, void *object) {
    item_def *const it = object;
    const def_key *const k = l->key;
    if (!strcmp(k->name, "salvage")) return add_amount(l, it->salvage, COUNT(it->salvage)) ? -1 : 1;
    if (!strcmp(k->name, "slot")) {
        if (k->count != 2) return fail(l, "slot needs a part slot and optional or required");
        const int slot = find_name(part_slot_names, PART_SLOT_COUNT, k->value[0]), need = find_name(need_ids, COUNT(need_ids), k->value[1]);
        if (slot < 0 || need < 1) return fail(l, "bad slot '%.40s %.40s'", k->value[0], k->value[1]);
        it->slots[slot] = (u8)need;
        return 1;
    }
    if (!strcmp(k->name, "scale")) {
        if (k->count != 2) return fail(l, "scale needs a stat and a factor");
        const int stat = find_name(stat_names, STAT_COUNT, k->value[0]);
        if (stat < 0) return fail(l, "unknown stat '%.40s'", k->value[0]);
        return number(l, k->value[1], 0, 100, &it->scale.v[stat]) ? -1 : 1;
    }
    return 0;
}

/* input ITEM COUNT [minimum N]... [role]    or    input any CLASS[+CLASS] COUNT [minimum N]... [role] */
static int recipe_input(loader *l, recipe_def *r) {
    const def_key *const k = l->key;
    if (r->input_count == COUNT(r->inputs)) return fail(l, "more than %d inputs", (int)COUNT(r->inputs));
    ingredient *const g = &r->inputs[r->input_count];
    *g = (ingredient){ .item = NONE16 };
    int at = 0;
    if (k->count >= 3 && !strcmp(k->value[0], "any")) {
        for (const char *p = k->value[1]; *p;) {
            const size_t n = strcspn(p, "+");
            int found = -1;
            for (int i = 0; i < MC_COUNT; i++)
                if (strlen(material_class_names[i]) == n && !memcmp(material_class_names[i], p, n)) found = i;
            if (found < 0) return fail(l, "unknown material class '%.40s'", p);
            g->classes |= 1u << found;
            p += n + (p[n] == '+');
        }
        if (!g->classes) return fail(l, "no material class");
        at = 2;
    } else {
        if (k->count < 2) return fail(l, "input needs an item and a count");
        if (reference(l, KIND_ITEM, k->value[0], &g->item)) return -1;
        at = 1;
    }
    if (integer(l, k->value[at++], 1, 1000, &g->count)) return -1;
    float *const minimums[] = { &g->min_hardness, &g->min_flexibility, &g->min_conductivity, &g->min_heat_resist, &g->min_insulation };
    static_assert(COUNT(minimums) == COUNT(minimum_ids));
    while (at < k->count) {
        if (!strcmp(k->value[at], "role")) { g->role = 1; at++; continue; }
        const int m = find_name(minimum_ids, COUNT(minimum_ids), k->value[at]);
        if (m < 0) return fail(l, "unknown property '%.40s'", k->value[at]);
        if (at + 1 >= k->count) return fail(l, "%s needs a number", k->value[at]);
        if (number(l, k->value[at + 1], 0, 10, minimums[m])) return -1;
        at += 2;
    }
    r->input_count++;
    return 1;
}

/* `station NAME [TIER]`, shared by recipes and pieces */
static int station_key(loader *l, u8 *station, u8 *tier) {
    const def_key *const k = l->key;
    if (k->count < 1 || k->count > 2) return fail(l, "station needs a name and maybe a tier");
    const int i = find_name(station_names, STATION_COUNT, k->value[0]);
    if (i < 0) return fail(l, "unknown station '%.40s'", k->value[0]);
    u16 t = i == STATION_HAND ? 0 : 1;
    if (k->count == 2 && integer(l, k->value[1], 0, 9, &t)) return -1;
    *station = (u8)i;
    *tier = (u8)t;
    return 1;
}

static int recipe_key(loader *l, void *object) {
    recipe_def *const r = object;
    if (!strcmp(l->key->name, "input")) return recipe_input(l, r);
    if (!strcmp(l->key->name, "station")) return station_key(l, &r->station, &r->station_tier);
    if (!strcmp(l->key->name, "output")) {
        if (add_amount(l, r->outputs, COUNT(r->outputs))) return -1;
        r->output_count++;
        return 1;
    }
    return 0;
}

static int research_key(loader *l, void *object) {
    research_def *const r = object;
    const def_key *const k = l->key;
    if (strcmp(k->name, "needs")) return 0;
    if (!k->count || r->prereq_count + k->count > (int)COUNT(r->prereqs)) return fail(l, "needs takes 1 to %d ids", (int)COUNT(r->prereqs));
    for (int i = 0; i < k->count; i++)
        if (reference(l, KIND_RESEARCH, k->value[i], &r->prereqs[r->prereq_count++])) return -1;
    return 1;
}

static int piece_key(loader *l, void *object) {
    piece_def *const p = object;
    if (!strcmp(l->key->name, "station")) return station_key(l, &p->station, &p->station_tier);
    if (!strcmp(l->key->name, "resist")) return resist(l, p->resist) ? -1 : 1;
    if (!strcmp(l->key->name, "cost")) {
        if (add_amount(l, p->cost, COUNT(p->cost))) return -1;
        p->cost_count++;
        return 1;
    }
    return 0;
}

static int loot_key(loader *l, void *object) {
    loot_def *const t = object;
    const def_key *const k = l->key;
    u16 a, b;
    if (!strcmp(k->name, "rolls")) {
        if (k->count != 2 || integer(l, k->value[0], 0, 32, &a) || integer(l, k->value[1], a, 32, &b)) return l->c->error[0] ? -1 : fail(l, "rolls needs a minimum and a maximum");
        t->rolls_min = (u8)a;
        t->rolls_max = (u8)b;
        return 1;
    }
    if (strcmp(k->name, "drop")) return 0;
    if (k->count != 4) return fail(l, "drop needs an item, a minimum, a maximum and a weight");
    if (t->entry_count == COUNT(t->entries)) return fail(l, "more than %d drops", (int)COUNT(t->entries));
    loot_entry *const e = &t->entries[t->entry_count++];
    return reference(l, KIND_ITEM, k->value[0], &e->item) || integer(l, k->value[1], 1, 1000, &e->min) ||
           integer(l, k->value[2], e->min, 1000, &e->max) || number(l, k->value[3], 0.001f, 1000, &e->weight) ? -1 : 1;
}

static int creature_key(loader *l, void *object) {
    creature_def *const c = object;
    if (!strcmp(l->key->name, "resist")) return resist(l, c->resist) ? -1 : 1;
    return 0;
}

static int node_key(loader *l, void *object) {
    node_def *const n = object;
    if (!strcmp(l->key->name, "yield")) return add_amount(l, n->yield, COUNT(n->yield)) ? -1 : 1;
    if (!strcmp(l->key->name, "finish")) return add_amount(l, n->finish, COUNT(n->finish)) ? -1 : 1;
    return 0;
}

static int model_key(loader *l, void *object) {
    model_def *const m = object;
    const def_key *const k = l->key;
    content *const c = l->c;
    float v[6];
    if (!strcmp(k->name, "lies")) { m->lies = 1; return 1; }
    if (strcmp(k->name, "box")) return 0;
    if (k->count != 6) return fail(l, "box needs a centre and a half size, six numbers");
    if (c->box_count == MAX_MODEL_BOXES) return fail(l, "more than %d boxes in total", MAX_MODEL_BOXES);
    for (int i = 0; i < 6; i++)
        if (number(l, k->value[i], i < 3 ? -100 : 0.001f, 100, &v[i])) return -1;
    if (!m->box_count) m->box_first = (u16)c->box_count;
    m->box_count++;
    c->boxes[c->box_count++] = (box){ { v[0], v[1], v[2] }, { v[3], v[4], v[5] } };
    const vec3 far = v3(fabsf(v[0]) + v[3], fabsf(v[1]) + v[4], fabsf(v[2]) + v[5]);
    m->radius = maxf(m->radius, v3_len(far));
    m->height = maxf(m->height, v[1] + v[4]);
    return 1;
}

/* --- defaults --- */

static void item_init(void *object) {
    item_def *const it = object;
    it->wear = it->part = it->material = 0xff;
    it->model = it->ammo = it->teaches = it->fills = NONE16;
    it->insight = NONE16;
    for (int i = 0; i < STAT_COUNT; i++) it->scale.v[i] = 1;
}
static void recipe_init(void *object) { recipe_def *const r = object; r->research = NONE16; r->seconds = 5; }
static void piece_init(void *object) {
    piece_def *const p = object;
    p->research = p->model = p->upgrade_to = NONE16;
    p->hp = 100; p->load = 1; p->strength = 8; p->weather_resist = 0.5f;
    p->shape = SHAPE_PROP;
}
static void loot_init(void *object) { loot_def *const t = object; t->model = NONE16; t->rolls_min = 1; t->rolls_max = 2; }
static void creature_init(void *object) {
    creature_def *const c = object;
    c->model = c->weapon_model = c->loot = NONE16;
    c->scale = c->group = c->night_factor = 1;
    c->attack = ATTACK_MELEE;
    c->tint[0] = c->tint[1] = c->tint[2] = 1;
}
static void node_init(void *object) {
    node_def *const n = object;
    n->model = n->stump_model = NONE16;
    n->hp = 1; n->respawn_hours = 48;
    n->min_height = 0.5f; n->max_height = 500; n->max_slope = 35;
    n->min_scale = 0.85f; n->max_scale = 1.2f;
}

/* Initials of the first words, for the fallback icon */
static void make_glyph(item_def *it) {
    int n = 0;
    for (const char *p = it->name; *p && n < 3; p++)
        if ((p == it->name || p[-1] == ' ') && (u8)*p < 128) it->glyph[n++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
}

static void item_finish(content *c, item_def *it) {
    static const u16 stacks[ITEM_KIND_COUNT] = { 100, 50, 10, 1, 1, 1, 20, 100, 1, 20 }, insight[ERA_COUNT] = { 3, 6, 10, 16, 24 };
    static const float colors[ITEM_KIND_COUNT][3] = { { .45f, .4f, .33f }, { .45f, .48f, .52f }, { .35f, .42f, .5f }, { .55f, .42f, .2f }, { .55f, .2f, .15f },
        { .25f, .4f, .3f }, { .6f, .45f, .25f }, { .6f, .5f, .15f }, { .1f, .3f, .6f }, { .4f, .35f, .45f } };
    if (!it->stack_max) it->stack_max = stacks[it->kind];
    if (it->insight == NONE16) it->insight = it->kind == ITEM_BLUEPRINT ? 0 : insight[it->era];
    if (!it->glyph[0]) make_glyph(it);
    if (it->icon_color[0] + it->icon_color[1] + it->icon_color[2] == 0)
        memcpy(it->icon_color, it->material != 0xff ? c->materials[it->material].color : colors[it->kind], sizeof it->icon_color);
}

/* Without salvage lines, taking a made thing apart returns half of what its first recipe took */
static void default_salvage(content *c) {
    u8 done[MAX_ITEMS] = { 0 };
    for (int i = 0; i < c->item_count; i++) {
        const item_def *const it = &c->items[i];
        done[i] = it->salvage[0].count || it->kind == ITEM_MATERIAL || it->kind == ITEM_CONSUMABLE || it->kind == ITEM_AMMO || it->kind == ITEM_BLUEPRINT;
    }
    for (int i = 0; i < c->recipe_count; i++) {
        const recipe_def *const r = &c->recipes[i];
        if (!r->output_count || r->assembles || done[r->outputs[0].item]) continue;
        item_def *const it = &c->items[r->outputs[0].item];
        done[r->outputs[0].item] = 1;
        for (int g = 0, n = 0; g < r->input_count && n < (int)COUNT(it->salvage); g++) {
            const int back = r->inputs[g].count / (2 * r->outputs[0].count);
            if (r->inputs[g].item != NONE16 && back) it->salvage[n++] = (amount){ r->inputs[g].item, (u16)back };
        }
    }
}

/* --- driver --- */

#define TABLE(m) offsetof(content, m)
static const struct kind_info {
    const char *file, *word;
    size_t table, count, size;
    int max, id_size;
    const field *fields;
    int (*extra)(loader *l, void *object);
    void (*init)(void *object);
} kinds[KIND_TYPES] = {
    [KIND_MATERIAL] = { "materials.def", "material", TABLE(materials), TABLE(material_count), sizeof(material_def), MAX_MATERIALS, 32, material_fields, 0, 0 },
    [KIND_MODEL] = { "models.def", "model", TABLE(models), TABLE(model_count), sizeof(model_def), MAX_MODELS, 40, 0, model_key, 0 },
    [KIND_ITEM] = { "items.def", "item", TABLE(items), TABLE(item_count), sizeof(item_def), MAX_ITEMS, 32, item_fields, item_key, item_init },
    [KIND_RESEARCH] = { "research.def", "research", TABLE(research), TABLE(research_count), sizeof(research_def), MAX_RESEARCH, 32, research_fields, research_key, 0 },
    [KIND_RECIPE] = { "recipes.def", "recipe", TABLE(recipes), TABLE(recipe_count), sizeof(recipe_def), MAX_RECIPES, 40, recipe_fields, recipe_key, recipe_init },
    [KIND_PIECE] = { "pieces.def", "piece", TABLE(pieces), TABLE(piece_count), sizeof(piece_def), MAX_PIECES_DEF, 40, piece_fields, piece_key, piece_init },
    [KIND_LOOT] = { "loot.def", "loot", TABLE(loot), TABLE(loot_count), sizeof(loot_def), MAX_LOOT_TABLES, 32, loot_fields, loot_key, loot_init },
    [KIND_CREATURE] = { "creatures.def", "creature", TABLE(creatures), TABLE(creature_count), sizeof(creature_def), MAX_CREATURE_DEFS, 32, creature_fields, creature_key, creature_init },
    [KIND_NODE] = { "nodes.def", "node", TABLE(nodes), TABLE(node_count), sizeof(node_def), MAX_NODE_DEFS, 32, node_fields, node_key, node_init },
};
/* Every definition starts with its id, so tables can be searched alike */
static_assert(!offsetof(material_def, id) && !offsetof(model_def, id) && !offsetof(item_def, id) && !offsetof(recipe_def, id) && !offsetof(research_def, id) &&
              !offsetof(piece_def, id) && !offsetof(creature_def, id) && !offsetof(node_def, id) && !offsetof(loot_def, id));

static int find_id(const content *c, def_type kind, const char *id) {
    const struct kind_info *const k = &kinds[kind];
    const char *const table = (const char *)c + k->table;
    const int count = *(const int *)((const char *)c + k->count);
    for (int i = 0; i < count; i++)
        if (!strcmp(table + (size_t)i * k->size, id)) return i;
    return -1;
}
int content_find_item(const content *c, const char *id) { return find_id(c, KIND_ITEM, id); }
int content_find_material(const content *c, const char *id) { return find_id(c, KIND_MATERIAL, id); }
int content_find_model(const content *c, const char *id) { return find_id(c, KIND_MODEL, id); }
int content_find_recipe(const content *c, const char *id) { return find_id(c, KIND_RECIPE, id); }
int content_find_research(const content *c, const char *id) { return find_id(c, KIND_RESEARCH, id); }
int content_find_piece(const content *c, const char *id) { return find_id(c, KIND_PIECE, id); }
int content_find_creature(const content *c, const char *id) { return find_id(c, KIND_CREATURE, id); }
int content_find_node(const content *c, const char *id) { return find_id(c, KIND_NODE, id); }
int content_find_loot(const content *c, const char *id) { return find_id(c, KIND_LOOT, id); }

static int reference(loader *l, def_type kind, const char *id, u16 *out) {
    const int i = find_ref(l->c, kind, id);
    if (i < 0) return fail(l, "%.40s: unknown %s '%.40s'", l->key->name, kinds[kind].word, id);
    *out = (u16)i;
    return 0;
}

static int register_ids(loader *l, const struct kind_info *k, def_type kind) {
    int *const count = (int *)((char *)l->c + k->count);
    for (int i = 0; i < l->file->block_count; i++) {
        l->block = &l->file->blocks[i];
        l->key = 0;
        if (strcmp(l->block->kind, k->word)) return fail(l, "expected '%s', found '%.40s'", k->word, l->block->kind);
        if (*count == k->max) return fail(l, "more than %d definitions", k->max);
        if (strlen(l->block->id) >= (size_t)k->id_size) return fail(l, "id '%.60s' is longer than %d bytes", l->block->id, k->id_size - 1);
        if (find_id(l->c, kind, l->block->id) >= 0) return fail(l, "'%s' is defined twice", l->block->id);
        strcpy((char *)l->c + k->table + (size_t)*count * k->size, l->block->id);
        ++*count;
    }
    return 0;
}

static int read_block(loader *l, const struct kind_info *k, void *object) {
    u64 seen[2] = { 0 };
    if (k->init) k->init(object);
    for (int i = 0; i < l->block->key_count; i++) {
        l->key = &l->block->keys[i];
        const field *f = k->fields;
        while (f && f->name && strcmp(f->name, l->key->name)) f++;
        if (f && f->name) {
            const size_t bit = (size_t)(f - k->fields);
            if (seen[bit / 64] >> (bit % 64) & 1) return fail(l, "'%s' is given twice", f->name);
            seen[bit / 64] |= 1ull << (bit % 64);
            if (read_field(l, f, object)) return -1;
            continue;
        }
        const int handled = k->extra ? k->extra(l, object) : 0;
        if (handled < 0) return -1;
        if (!handled) return fail(l, "%s has no key '%.40s'", k->word, l->key->name);
    }
    l->key = 0;
    return 0;
}
static_assert(COUNT(item_fields) <= 128 && COUNT(piece_fields) <= 128);

/* What a definition cannot do without */
static int check_block(loader *l, def_type kind, void *object) {
    if (kind == KIND_ITEM) {
        const item_def *const it = object;
        if (!it->name[0] || !def_find(l->block, "kind")) return fail(l, "item '%s' needs a name and a kind", it->id);
        if ((it->kind == ITEM_WEARABLE) != (it->wear != 0xff)) return fail(l, "item '%s': wear and kind wearable go together", it->id);
        if ((it->kind == ITEM_PART) != (it->part != 0xff)) return fail(l, "item '%s': part and kind part go together", it->id);
        if ((it->kind == ITEM_BLUEPRINT) != (it->teaches != NONE16)) return fail(l, "item '%s': teaches and kind blueprint go together", it->id);
        item_finish(l->c, object);
    } else if (kind == KIND_RECIPE) {
        recipe_def *const r = object;
        if (!r->input_count || !r->output_count) return fail(l, "recipe '%s' needs inputs and outputs", r->id);
        if (!r->name[0]) snprintf(r->name, sizeof r->name, "%s", l->c->items[r->outputs[0].item].name);
    } else if (kind == KIND_PIECE) {
        const piece_def *const p = object;
        if (!p->name[0]) return fail(l, "piece '%s' needs a name", p->id);
        if ((p->device == DEVICE_STATION) != (p->station != STATION_HAND)) return fail(l, "piece '%s': device station and a station go together", p->id);
    } else if (kind == KIND_LOOT) {
        if (!((const loot_def *)object)->entry_count) return fail(l, "loot '%s' drops nothing", l->block->id);
    } else if (kind == KIND_RESEARCH) {
        if (!((const research_def *)object)->name[0] || !((const research_def *)object)->cost) return fail(l, "research '%s' needs a name and a cost", l->block->id);
    } else if (kind == KIND_CREATURE) {
        const creature_def *const cr = object;
        if (!cr->name[0] || !cr->hp || !cr->radius || !cr->height) return fail(l, "creature '%s' needs name, hp, radius and height", cr->id);
    } else if (kind == KIND_NODE) {
        const node_def *const n = object;
        if (!n->name[0] || !n->grounds) return fail(l, "node '%s' needs a name and grounds", n->id);
        if (n->min_height > n->max_height || n->min_scale > n->max_scale) return fail(l, "node '%s': minimum above maximum", n->id);
    } else if (kind == KIND_MATERIAL) {
        if (!((const material_def *)object)->name[0]) return fail(l, "material '%s' needs a name", l->block->id);
    }
    return 0;
}

int content_load(content *c, const char *data_dir) {
    def_file files[KIND_TYPES] = { 0 };
    loader l = { .c = c };
    int result = -1;
    memset(c, 0, sizeof *c);
    for (int k = 0; k < KIND_TYPES; k++) {
        char path[1024];
        if (snprintf(path, sizeof path, "%s/%s", data_dir, kinds[k].file) >= (int)sizeof path) { snprintf(c->error, sizeof c->error, "path too long"); goto done; }
        if (def_load(&files[k], path)) { memcpy(c->error, files[k].error, sizeof c->error); goto done; }
        l.file = &files[k];
        if (register_ids(&l, &kinds[k], (def_type)k)) goto done;
    }
    for (int k = 0; k < KIND_TYPES; k++) {
        l.file = &files[k];
        for (int i = 0; i < files[k].block_count; i++) {
            void *const object = (char *)c + kinds[k].table + (size_t)i * kinds[k].size;
            l.block = &files[k].blocks[i];
            l.key = 0;
            if (read_block(&l, &kinds[k], object) || check_block(&l, (def_type)k, object)) goto done;
        }
    }
    default_salvage(c);
    result = 0;
done:
    for (int k = 0; k < KIND_TYPES; k++) def_free(&files[k]);
    return result;
}
