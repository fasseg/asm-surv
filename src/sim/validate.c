/* Finds content that loads but cannot work: dead ends, missing sources, impossible recipes. */
#include "sim/content.h"
#include <stdio.h>

enum { PARTS_MAX = 5 /* STACK_PARTS */, NODE_LIMIT = 70000, ORDERS = 24 };
#define MAP_HECTARES (4 * WORLD_HALF * WORLD_HALF / 10000)

typedef struct checker {
    const content *c;
    void (*report)(const char *line);
    int problems;
} checker;

/* What a player starting with nothing can reach */
typedef struct progress {
    u8 item[MAX_ITEMS], piece[MAX_PIECES_DEF], known[MAX_RESEARCH], recipe[MAX_RECIPES];
    int loot;            /* 0: ignore containers and armed enemies, except for blueprints */
    int power;           /* something makes power */
    int insight;         /* left to spend */
} progress;

__attribute__((format(printf, 2, 3)))
static void problem(checker *k, const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    k->problems++;
    if (k->report) k->report(line);
}

static int researched(const progress *p, u16 research) { return research == NONE16 || p->known[research]; }

/* Does this input accept that item? Items without a fixed material can be made of whatever fits */
static int accepts(const content *c, const ingredient *g, int item) {
    const item_def *const it = &c->items[item];
    if (g->item != NONE16 && g->item != item) return 0;
    if (g->item == NONE16 && it->kind != ITEM_MATERIAL) return 0;
    if (it->material == 0xff) return g->item != NONE16;
    const material_def *const m = &c->materials[it->material];
    return (g->item != NONE16 || m->classes & g->classes) && m->hardness >= g->min_hardness && m->flexibility >= g->min_flexibility &&
           m->conductivity >= g->min_conductivity && m->heat_resist >= g->min_heat_resist && m->insulation >= g->min_insulation;
}

static void obtain(const content *c, progress *p, int item, int *changed) {
    if (p->item[item]) return;
    p->item[item] = 1;
    p->insight += c->items[item].insight;
    *changed = 1;
}

static int station_ready(const content *c, const progress *p, const recipe_def *r) {
    if (r->station == STATION_HAND) return 1;
    for (int i = 0; i < c->piece_count; i++) {
        const piece_def *const s = &c->pieces[i];
        if (p->piece[i] && s->station == r->station && s->station_tier >= r->station_tier && s->max_temperature >= r->temperature &&
            (p->power || (r->power <= 0 && s->power >= 0))) return 1;
    }
    return 0;
}

/* Weak material and quality cost a tool up to a quarter of its power */
static int tool_power(const content *c, const progress *p, int tool) {
    static const u8 stats[TOOL_KIND_COUNT] = { STAT_chop, STAT_mine, STAT_cut, STAT_dig, STAT_hammer, STAT_hammer };
    float best = 0;
    for (int i = 0; i < c->item_count; i++)
        if (p->item[i] && c->items[i].kind != ITEM_PART) best = maxf(best, c->items[i].stats.v[stats[tool]]);
    return (int)(best * 0.75f);
}

static int is_animal(const creature_def *cr) { return cr->mind != MIND_HUMAN && cr->mind != MIND_DRONE; }

/* Everything reachable with the research known so far */
static void expand(const content *c, progress *p) {
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < c->node_count; i++) {
            const node_def *const n = &c->nodes[i];
            if (!n->pickup && tool_power(c, p, n->tool) < n->min_power) continue;
            for (size_t y = 0; y < COUNT(n->yield); y++) if (n->yield[y].count) obtain(c, p, n->yield[y].item, &changed);
            for (size_t y = 0; y < COUNT(n->finish); y++) if (n->finish[y].count) obtain(c, p, n->finish[y].item, &changed);
        }
        for (int i = 0; i < c->loot_count; i++) {
            int by_animal = 0;
            for (int k = 0; k < c->creature_count; k++) by_animal |= c->creatures[k].loot == i && is_animal(&c->creatures[k]);
            for (int e = 0; e < c->loot[i].entry_count; e++) {
                const u16 item = c->loot[i].entries[e].item;
                if (p->loot || by_animal || c->items[item].kind == ITEM_BLUEPRINT) obtain(c, p, item, &changed);
            }
        }
        for (int i = 0; i < c->piece_count; i++) {
            const piece_def *const s = &c->pieces[i];
            int ok = !p->piece[i] && s->cost_count && researched(p, s->research);
            for (int k = 0; ok && k < s->cost_count; k++) ok = p->item[s->cost[k].item];
            if (!ok) continue;
            p->piece[i] = 1;
            p->power |= s->power > 0;
            changed = 1;
        }
        for (int i = 0; i < c->recipe_count; i++) {
            const recipe_def *const r = &c->recipes[i];
            int ok = !p->recipe[i] && researched(p, r->research) && station_ready(c, p, r);
            for (int k = 0; ok && k < r->input_count; k++) {
                int found = 0;
                for (int item = 0; item < c->item_count && !found; item++) found = p->item[item] && accepts(c, &r->inputs[k], item);
                ok = found;
            }
            if (!ok) continue;
            p->recipe[i] = 1;
            changed = 1;
            for (int k = 0; k < r->output_count; k++) obtain(c, p, r->outputs[k].item, &changed);
        }
    }
}

/* Research of an era needs a research station of that tier. The stone age needs none */
static int research_open(const content *c, const progress *p, int index) {
    const research_def *const r = &c->research[index];
    if (p->known[index]) return 0;
    for (int i = 0; i < r->prereq_count; i++)
        if (!p->known[r->prereqs[i]]) return 0;
    if (r->blueprint_only) {
        int found = 0;
        for (int i = 0; i < c->item_count; i++) found |= p->item[i] && c->items[i].teaches == index;
        if (!found) return 0;
    }
    int best = 0;
    for (int i = 0; i < c->piece_count; i++)
        if (p->piece[i] && c->pieces[i].station == STATION_RESEARCH && (c->pieces[i].power >= 0 || p->power)) best = maxi(best, c->pieces[i].station_tier);
    return best >= r->era;
}

/* Plays research to the end: cheapest first, or in random order with an rng. Returns 1 when it ran out of insight */
static int play(const content *c, progress *p, rng *random) {
    for (;;) {
        expand(c, p);
        int pick = -1, open = 0, affordable = 0;
        for (int i = 0; i < c->research_count; i++) {
            if (!research_open(c, p, i)) continue;
            open++;
            if (c->research[i].cost > p->insight) continue;
            affordable++;
            if (random ? !rng_below(random, (u32)affordable) : pick < 0 || c->research[i].cost < c->research[pick].cost) pick = i;
        }
        if (pick < 0) return open > 0;
        p->insight -= c->research[pick].cost;
        p->known[pick] = 1;
    }
}

static void check_research(checker *k) {
    const content *const c = k->c;
    u8 done[MAX_RESEARCH] = { 0 };
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < c->research_count; i++) {
            int ready = !done[i];
            for (int n = 0; n < c->research[i].prereq_count; n++) ready &= done[c->research[i].prereqs[n]];
            if (ready) done[i] = 1, changed = 1;
        }
    }
    for (int i = 0; i < c->research_count; i++) {
        const research_def *const r = &c->research[i];
        if (!done[i]) problem(k, "research %s: is part of a cycle or behind one", r->id);
        int used = 0, taught = 0;
        for (int n = 0; n < c->recipe_count; n++) used |= c->recipes[n].research == i;
        for (int n = 0; n < c->piece_count; n++) used |= c->pieces[n].research == i;
        for (int n = 0; n < c->item_count; n++) taught |= c->items[n].teaches == i;
        if (!used) problem(k, "research %s: unlocks no recipe and no piece", r->id);
        if (r->blueprint_only && !taught) problem(k, "research %s: no blueprint teaches it", r->id);
        for (int n = 0; n < r->prereq_count; n++)
            if (c->research[r->prereqs[n]].era > r->era) problem(k, "research %s: needs %s from a later era", r->id, c->research[r->prereqs[n]].id);
    }
}

static void check_sources(checker *k) {
    const content *const c = k->c;
    u8 source[MAX_ITEMS] = { 0 };
    for (int i = 0; i < c->recipe_count; i++)
        for (int n = 0; n < c->recipes[i].output_count; n++) source[c->recipes[i].outputs[n].item] = 1;
    for (int i = 0; i < c->node_count; i++) {
        const node_def *const d = &c->nodes[i];
        int any = 0;
        for (size_t n = 0; n < COUNT(d->yield); n++) if (d->yield[n].count) source[d->yield[n].item] = 1, any = 1;
        for (size_t n = 0; n < COUNT(d->finish); n++) if (d->finish[n].count) source[d->finish[n].item] = 1, any = 1;
        if (!any) problem(k, "node %s: gives nothing", d->id);
        if (d->pickup && !d->finish[0].count) problem(k, "node %s: a pickup needs finish items", d->id);
    }
    for (int i = 0; i < c->loot_count; i++)
        for (int n = 0; n < c->loot[i].entry_count; n++) source[c->loot[i].entries[n].item] = 1;
    for (int i = 0; i < c->item_count; i++)
        if (!source[i]) problem(k, "item %s: has no source", c->items[i].id);
}

static void check_items(checker *k) {
    const content *const c = k->c;
    for (int i = 0; i < c->item_count; i++) {
        const item_def *const it = &c->items[i];
        if (it->model == NONE16) problem(k, "item %s: no model", it->id);
        if (it->stats.v[STAT_weight] <= 0) problem(k, "item %s: no weight", it->id);
        if ((it->kind == ITEM_TOOL || it->kind == ITEM_WEARABLE || (it->kind == ITEM_WEAPON && it->attack != ATTACK_THROW)) && it->stats.v[STAT_durability] <= 0)
            problem(k, "item %s: no durability", it->id);
        if (it->kind != ITEM_WEAPON) continue;
        if (it->attack == ATTACK_NONE || it->stats.v[STAT_damage] <= 0 || it->stats.v[STAT_rate] <= 0) problem(k, "weapon %s: no attack, damage or rate", it->id);
        if (it->attack != ATTACK_BOW && it->attack != ATTACK_GUN && it->attack != ATTACK_BEAM) continue;
        if (it->ammo != NONE16) {
            if (c->items[it->ammo].kind != ITEM_AMMO) problem(k, "weapon %s: %s is not ammo", it->id, c->items[it->ammo].id);
            if (it->stats.v[STAT_magazine] < 1) problem(k, "weapon %s: no magazine", it->id);
        } else {
            int cells = 0;
            for (int n = 0; n < c->item_count; n++) cells |= c->items[n].part == PART_CELL && c->items[n].stats.v[STAT_magazine] >= it->stats.v[STAT_energy_use];
            if (it->slots[PART_CELL] != 2 || it->stats.v[STAT_energy_use] <= 0 || !cells) problem(k, "weapon %s: neither ammo nor a cell to fire with", it->id);
        }
    }
}

static void check_recipes(checker *k) {
    const content *const c = k->c;
    for (int i = 0; i < c->recipe_count; i++) {
        const recipe_def *const r = &c->recipes[i];
        const item_def *const out = &c->items[r->outputs[0].item];
        int roles = 0;
        for (int n = 0; n < r->input_count; n++) roles += r->inputs[n].role;
        if (roles > 1) problem(k, "recipe %s: %d inputs decide the material", r->id, roles);
        const int plain = out->kind == ITEM_CONSUMABLE || out->kind == ITEM_BLUEPRINT || out->kind == ITEM_MISC;
        if (!roles && out->material == 0xff && !plain) problem(k, "recipe %s: nothing decides the material of %s", r->id, out->id);
        if (!r->assembles) continue;
        u8 filled[PART_SLOT_COUNT] = { 0 };
        if (r->input_count > PARTS_MAX) problem(k, "recipe %s: more than %d parts", r->id, PARTS_MAX);
        for (int n = 0; n < r->input_count; n++) {
            const ingredient *const g = &r->inputs[n];
            const u8 slot = g->item == NONE16 ? 0xff : c->items[g->item].part;
            if (slot == 0xff || g->count != 1 || !out->slots[slot] || filled[slot]++) problem(k, "recipe %s: input %d does not fit a free slot", r->id, n + 1);
        }
        for (int s = 0; s < PART_SLOT_COUNT; s++)
            if (out->slots[s] == 2 && !filled[s]) problem(k, "recipe %s: required %s missing", r->id, part_slot_names[s]);
    }
}

static void check_world(checker *k) {
    const content *const c = k->c;
    for (int i = 0; i < c->piece_count; i++) {
        const piece_def *const p = &c->pieces[i];
        if (p->model == NONE16) problem(k, "piece %s: no model", p->id);
        if (p->upgrade_to == NONE16) {
            if (p->shape != SHAPE_PROP && p->tier < 3) problem(k, "piece %s: no upgrade", p->id);
        } else if (c->pieces[p->upgrade_to].shape != p->shape || c->pieces[p->upgrade_to].tier <= p->tier) {
            problem(k, "piece %s: %s is no upgrade", p->id, c->pieces[p->upgrade_to].id);
        }
    }
    for (int i = 0; i < c->creature_count; i++) {
        const creature_def *const cr = &c->creatures[i];
        if (cr->model == NONE16) problem(k, "creature %s: no model", cr->id);
        if (cr->loot == NONE16) problem(k, "creature %s: no loot", cr->id);
        if (!cr->biomes) problem(k, "creature %s: lives nowhere", cr->id);
    }
    for (int i = 0; i < c->loot_count; i++)
        if (c->loot[i].model == NONE16) problem(k, "loot %s: no model", c->loot[i].id);
    for (int b = 0; b < BIOME_COUNT; b++) {
        float sum = 0;
        for (int i = 0; i < c->node_count; i++) sum += c->nodes[i].density[b];
        if (sum * MAP_HECTARES > NODE_LIMIT) problem(k, "nodes: %.1f per hectare in biome %d would pass %d on a full map", (double)sum, b, NODE_LIMIT);
    }
    for (int i = 0; i < c->node_count; i++)
        if (c->nodes[i].model == NONE16) problem(k, "node %s: no model", c->nodes[i].id);
}

static void check_progress(checker *k) {
    const content *const c = k->c;
    progress full = { .loot = 1 }, bare = { 0 };
    if (play(c, &full, 0)) problem(k, "progress: insight runs out, %d left", full.insight);
    for (int i = 0; i < c->research_count; i++)
        if (!full.known[i]) problem(k, "research %s: unreachable", c->research[i].id);
    for (int i = 0; i < c->recipe_count; i++) {
        const recipe_def *const r = &c->recipes[i];
        if (r->research != NONE16 && !full.known[r->research]) problem(k, "recipe %s: its research %s is unreachable", r->id, c->research[r->research].id);
        else if (!full.recipe[i]) problem(k, "recipe %s: cannot be made, missing an input or a station (%s, tier %d, %.0f degrees)", r->id, station_names[r->station], r->station_tier, (double)r->temperature);
    }
    for (int i = 0; i < c->piece_count; i++)
        if (c->pieces[i].cost_count && !full.piece[i]) problem(k, "piece %s: cannot be built", c->pieces[i].id);
    for (int i = 0; i < c->item_count; i++)
        if (!full.item[i]) problem(k, "item %s: unreachable", c->items[i].id);

    /* Loot is luck. Every recipe must also be reachable without it, blueprints aside */
    const int stuck = play(c, &bare, 0);
    if (stuck) problem(k, "progress without loot: insight runs out, %d left", bare.insight);
    for (int i = 0; i < c->recipe_count; i++)
        if (full.recipe[i] && !bare.recipe[i]) problem(k, "recipe %s: only reachable with looted items", c->recipes[i].id);

    /* Nor may an unlucky order of research lock the tree */
    rng random = rng_seed(1);
    for (int i = 0; !stuck && i < ORDERS; i++) {
        progress p = { 0 };
        if (!play(c, &p, &random)) continue;
        int known = 0;
        for (int n = 0; n < c->research_count; n++) known += p.known[n];
        problem(k, "progress: an unlucky research order gets stuck after %d with %d insight", known, p.insight);
        break;
    }
}

int content_validate(const content *c, void (*report)(const char *line)) {
    checker k = { .c = c, .report = report };
    check_research(&k);
    check_sources(&k);
    check_items(&k);
    check_recipes(&k);
    check_world(&k);
    check_progress(&k);
    return k.problems;
}
