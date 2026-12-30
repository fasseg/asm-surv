/* Crafting: choosing ingredients, queues in the hand and at stations, and what comes out. */
#include "sim/sim.h"
#include <stdio.h>

enum { SOLVE_STEPS = 256 };
#define STATION_REACH 6.0f

static const char *const station_reason[STATION_COUNT] = {
    [STATION_HAND] = "Made by hand",
    [STATION_WORKBENCH] = "Needs a workbench",
    [STATION_CAMPFIRE] = "Needs a campfire",
    [STATION_KILN] = "Needs a kiln",
    [STATION_FORGE] = "Needs a forge",
    [STATION_TANNERY] = "Needs a tanning rack",
    [STATION_LOOM] = "Needs a loom",
    [STATION_CRUSHER] = "Needs a crusher",
    [STATION_ARC_FURNACE] = "Needs an arc furnace",
    [STATION_MACHINE_SHOP] = "Needs a machine shop",
    [STATION_CHEM_LAB] = "Needs a chemistry lab",
    [STATION_ELECTRONICS] = "Needs an electronics bench",
    [STATION_FABRICATOR] = "Needs a fabricator",
    [STATION_ASSEMBLER] = "Needs an assembler",
    [STATION_RESEARCH] = "Needs a research station",
};

void skill_gain(sim *s, u32 who, skill_kind k, float gain) {
    if (who >= MAX_PLAYERS || !s->players[who].used) return;
    float *const v = &s->players[who].skill[k];
    const float before = *v;
    *v = clampf(before + gain * (1 - before / 110), 0, 100);
    if ((int)(*v / 5) > (int)(before / 5)) sim_emit_to(s, who, EV_SKILL_UP, s->players[who].body.pos, (u32)k, (u16)k, *v);
}

int recipe_known(const sim *s, u32 who, int recipe) {
    if (recipe < 0 || recipe >= s->c->recipe_count) return 0;
    const u16 r = s->c->recipes[recipe].research;
    return s->players[who].cheats.craft_free || r == NONE16 || (r < MAX_RESEARCH && s->players[who].known[r] == 1);
}

static int stack_material(const content *c, const item_stack *st) {
    const int m = st->material != 0xff ? st->material : c->items[st->item].material;
    return m < c->material_count ? m : -1;
}

/* Classes only match raw materials, so that nobody forges an ingot out of a good axe. */
int ingredient_matches(const content *c, const ingredient *g, const item_stack *st) {
    if (stack_empty(st) || st->item >= c->item_count) return 0;
    if (g->item != NONE16) {
        if (g->item != st->item) return 0;
    } else if (c->items[st->item].kind != ITEM_MATERIAL) return 0;
    const int m = stack_material(c, st);
    const int picky = g->min_hardness > 0 || g->min_flexibility > 0 || g->min_conductivity > 0 || g->min_heat_resist > 0 || g->min_insulation > 0;
    if (m < 0) return g->item != NONE16 && !picky;
    const material_def *const d = &c->materials[m];
    if (g->item == NONE16 && !(d->classes & g->classes)) return 0;
    return d->hardness >= g->min_hardness && d->flexibility >= g->min_flexibility && d->conductivity >= g->min_conductivity &&
           d->heat_resist >= g->min_heat_resist && d->insulation >= g->min_insulation;
}

/* --- choosing ingredients --- */

/* What may be used: the slots of the bag, those of the station itself, then what the chests hold, a kind of thing at a
 * time. What lies ready in the station goes first, then the bag, then the chests, and the wood under a fire last. */
enum { SOURCES = BAG_SLOTS + CONTAINER_SLOTS + STOCK_KINDS };
enum { TURN_READY, TURN_BAG, TURN_CHESTS, TURN_FUEL, TURNS };
typedef struct plan {
    const content *c;
    const recipe_def *r;
    const u16 *slots;                  /* wishes of the player, may be 0 */
    const stock_list *k;
    int batch, steps, count;
    u8 order[6], turn[SOURCES];
    const item_stack *at[SOURCES];     /* of the chests: one that is like all of them */
    int has[SOURCES], left[SOURCES];
    u16 take[6][SOURCES];
} plan;

static const piece *device_piece(const sim *s, u32 dev) {
    if (dev >= MAX_DEVICES || !s->devices[dev].used) return 0;
    const u32 p = s->devices[dev].piece;
    return p < MAX_PIECES && s->pieces[p].used && s->pieces[p].def < s->c->piece_count ? &s->pieces[p] : 0;
}
static u32 place_of(const sim *s, const recipe_def *r, u32 dev) {
    if (r->station != STATION_HAND) return dev;
    const piece *const p = device_piece(s, dev);
    return p && s->c->pieces[p->def].station == STATION_WORKBENCH ? dev : NONE32;
}
u32 recipe_place(const sim *s, int recipe, u32 dev) { return recipe >= 0 && recipe < s->c->recipe_count ? place_of(s, &s->c->recipes[recipe], dev) : NONE32; }

/* The slots of the station the recipe is made at, 0 for what hands make */
static const container *station_slots(const sim *s, const recipe_def *r, u32 dev) {
    if (place_of(s, r, dev) == NONE32 || !device_piece(s, dev) || s->devices[dev].kind != DEVICE_STATION) return 0;
    const u16 k = s->devices[dev].container;
    return k < MAX_CONTAINERS && s->containers[k].used ? &s->containers[k] : 0;
}
static void source(plan *p, const item_stack *st, u32 has, int turn) {
    p->at[p->count] = st; p->has[p->count] = stack_empty(st) ? 0 : (int)has; p->turn[p->count++] = (u8)turn;
}
static void sources(plan *p, const sim *s, u32 who, const recipe_def *r, u32 dev, const stock_list *k) {
    p->c = s->c; p->r = r; p->k = k; p->count = 0;
    for (int i = 0; i < BAG_SLOTS; i++) source(p, &s->players[who].bag[i], s->players[who].bag[i].count, TURN_BAG);
    const container *const in = station_slots(s, r, dev);
    if (in) {
        const piece_def *const d = &s->c->pieces[device_piece(s, dev)->def];
        const int burns = d->power >= 0 && d->max_temperature > 0;
        for (int i = 0; i < in->slots && i < CONTAINER_SLOTS; i++)
            source(p, &in->slot[i], in->slot[i].count, burns && !stack_empty(&in->slot[i]) && s->c->items[in->slot[i].item].fuel > 0 ? TURN_FUEL : TURN_READY);
    }
    for (int i = 0; i < k->kinds; i++) {
        int fits = 0;                            /* a base holds much that has nothing to do with this */
        for (int g = 0; g < r->input_count && !fits; g++) fits = ingredient_matches(s->c, &r->inputs[g], &k->kind[i].like);
        if (fits) source(p, &k->kind[i].like, k->kind[i].count, TURN_CHESTS);
    }
}
static int wished(const plan *p, int i, u16 wish) { return wish < BAG_SLOTS ? i == wish : stock_wished(wish) && p->turn[i] == TURN_CHESTS && stock_wish(p->at[i]) == wish; }

static float slot_cost(const content *c, const item_stack *st) {
    const int m = stack_material(c, st);
    float cost = (float)c->items[st->item].era * 1000 + st->quality * 0.05f;
    if (m >= 0) {
        const material_def *const d = &c->materials[m];
        cost += 10 * (d->hardness + d->flexibility + d->conductivity + d->heat_resist + d->insulation);
    }
    return cost;
}

static int solve(plan *p, int depth) {
    if (depth == p->r->input_count) return 1;
    if (--p->steps < 0) return 0;
    const int g = p->order[depth];
    const ingredient *const in = &p->r->inputs[g];
    const int need = in->count * p->batch;
    const u16 wish = p->slots ? p->slots[g] : NONE16;
    u8 tried[SOURCES] = { 0 };
    for (;;) {
        int lead = -1;
        float best = 0;
        for (int i = 0; i < p->count; i++) {
            if (tried[i] || p->left[i] <= 0 || !ingredient_matches(p->c, in, p->at[i])) continue;
            const float cost = wished(p, i, wish) ? -1 : slot_cost(p->c, p->at[i]) + 1e5f * (float)p->turn[i];
            if (lead < 0 || cost < best) { lead = i; best = cost; }
        }
        if (lead < 0) return 0;
        int total = 0;
        for (int i = 0; i < p->count; i++)
            if (p->left[i] > 0 && stock_alike(p->at[lead], p->at[i])) { total += p->left[i]; tried[i] = 1; }
        if (total < need) continue;
        int want = need;
        for (int now = -1; now < TURNS; now++) for (int k = 0; k < p->count && want; k++) { /* the leader first, then the rest of its kind */
            if (now < 0 ? k != lead : k == lead || p->turn[k] != now) continue;
            if (p->left[k] <= 0 || !stock_alike(p->at[lead], p->at[k])) continue;
            const int n = mini(want, p->left[k]);
            p->take[g][k] = (u16)n;
            p->left[k] -= n;
            want -= n;
        }
        if (solve(p, depth + 1)) return 1;
        for (int i = 0; i < p->count; i++) { p->left[i] += p->take[g][i]; p->take[g][i] = 0; }
    }
}

/* sources() first. May be asked again for another batch */
static int plan_make(plan *p, const u16 *slots, int batch) {
    const recipe_def *const r = p->r;
    p->slots = slots; p->batch = batch; p->steps = SOLVE_STEPS;
    for (int g = 0; g < r->input_count; g++) memset(p->take[g], 0, sizeof p->take[g][0] * (size_t)p->count);
    int n = 0;
    for (int pass = 0; pass < 2; pass++) /* exact items first: they have no alternative */
        for (int i = 0; i < r->input_count; i++)
            if ((r->inputs[i].item == NONE16) == pass) p->order[n++] = (u8)i;
    memcpy(p->left, p->has, sizeof p->left[0] * (size_t)p->count);
    return solve(p, 0);
}

/* n of source i for ingredient g, added up. What the ingredients before it take of the same chests is not there any more */
typedef struct sums { u32 count, quality, wear; } sums;
static void sum_up(const plan *p, int g, int i, u32 n, sums *t) {
    if (p->turn[i] != TURN_CHESTS) { t->count += n; t->quality += n * p->at[i]->quality; t->wear += n * p->at[i]->durability; return; }
    u32 skip = 0;
    for (int h = 0; h < g; h++) skip += p->take[h][i];
    for (int c = 0; c < p->k->chests && n; c++)
        for (int q = 0; q < p->k->slots[c] && n; q++) {
            const item_stack *const st = &p->k->in[c][q];
            if (stack_empty(st) || !stock_alike(p->at[i], st)) continue;
            const u32 gone = skip < st->count ? skip : st->count, left = st->count - gone, m = n < left ? n : left;
            skip -= gone; n -= m;
            t->count += m; t->quality += m * st->quality; t->wear += m * st->durability;
        }
}

/* What the plan takes for ingredient g, as one stack */
static item_stack plan_stack(const plan *p, int g) {
    item_stack out = EMPTY_STACK;
    sums t = { 0 };
    for (int i = 0; i < p->count; i++) {
        if (!p->take[g][i]) continue;
        if (!t.count) out = *p->at[i];
        sum_up(p, g, i, p->take[g][i], &t);
    }
    if (!t.count) return EMPTY_STACK;
    out.count = (u16)t.count;
    out.quality = (u8)(t.quality / t.count);
    out.durability = (u16)(t.wear / t.count);
    return out;
}

/* n of source i are used up: the one place that knows where a source lies */
static void source_take(sim *s, u32 who, u32 dev, const plan *p, int i, int n) {
    if (p->turn[i] == TURN_CHESTS) { stock_take(s, p->k, p->at[i], n); return; }
    item_stack *const st = i < BAG_SLOTS ? &s->players[who].bag[i] : &s->containers[s->devices[dev].container].slot[i - BAG_SLOTS];
    st->count = (u16)(st->count - n);
    if (!st->count) *st = EMPTY_STACK;
}

/* --- rules --- */

int ingredient_stored(const content *c, const ingredient *g, const stock_list *k) {
    u32 n = 0;
    for (int i = 0; i < k->kinds; i++) if (ingredient_matches(c, g, &k->kind[i].like)) n += k->kind[i].count;
    return (int)n;
}

int ingredient_have(const sim *s, u32 who, int recipe, const ingredient *g, u32 dev, const stock_list *k) {
    stock_list now;
    if (!k) { stock_open(s, who, &now); k = &now; }
    int n = ingredient_stored(s->c, g, k);
    for (int i = 0; i < BAG_SLOTS; i++) if (ingredient_matches(s->c, g, &s->players[who].bag[i])) n += s->players[who].bag[i].count;
    const container *const in = station_slots(s, &s->c->recipes[recipe], dev);
    for (int i = 0; in && i < in->slots && i < CONTAINER_SLOTS; i++) if (ingredient_matches(s->c, g, &in->slot[i])) n += in->slot[i].count;
    return n;
}

/* Everything but the ingredients */
static const char *blocked(const sim *s, u32 who, int recipe, u32 dev) {
    const player *const me = &s->players[who];
    if (recipe < 0 || recipe >= s->c->recipe_count) return "Unknown recipe";
    if (!recipe_known(s, who, recipe)) return "Not researched yet";
    if (me->life.dead) return "You are dead";
    const recipe_def *const r = &s->c->recipes[recipe];
    const int by_hand = r->station == STATION_HAND;
    if (by_hand && place_of(s, r, dev) == NONE32) return me->craft[QUEUE_LEN - 1].count ? "The queue is full" : 0;
    if (me->cheats.craft_free && dev == NONE32) return me->craft[QUEUE_LEN - 1].count ? "The queue is full" : 0;
    const piece *const p = device_piece(s, dev);
    if (!p) return station_reason[r->station < STATION_COUNT ? r->station : 0];
    const piece_def *const d = &s->c->pieces[p->def];
    if (d->station != r->station && !by_hand) return station_reason[r->station < STATION_COUNT ? r->station : 0];
    if (d->station_tier < r->station_tier) return "Needs a better station";
    if (r->temperature > 0 && d->max_temperature < r->temperature) return "This station does not get hot enough";
    if (v3_dist(p->pos, me->body.pos) > STATION_REACH) return "Too far from the station";
    if (s->devices[dev].queue[QUEUE_LEN - 1].count) return "The queue is full";
    /* One at a time: what it makes is theirs to fetch. And only who may use it sets it going */
    if (!sim_may_open(s, who, dev)) return "Somebody else's work is in it";
    if (!sim_may(s, who, s->devices[dev].piece, RIGHT_USE)) return "Locked";
    return 0;
}

int recipe_most(const sim *s, u32 who, int recipe, const u16 slots[6], u32 dev, const stock_list *k, int most) {
    if (recipe < 0 || recipe >= s->c->recipe_count || s->players[who].cheats.craft_free) return most;
    stock_list now;
    plan p;
    if (!k) { stock_open(s, who, &now); k = &now; }
    sources(&p, s, who, &s->c->recipes[recipe], dev, k);
    int can = 0;
    for (int no = most + 1; no - can > 1;) {
        const int half = (can + no) / 2;
        if (plan_make(&p, slots, half)) can = half; else no = half;
    }
    return can;
}

int recipe_can(const sim *s, u32 who, int recipe, u32 dev, const stock_list *k, const char **why) {
    const char *reason = blocked(s, who, recipe, dev);
    if (!reason && !s->players[who].cheats.craft_free) {
        const recipe_def *const r = &s->c->recipes[recipe];
        stock_list now;
        plan p;
        if (!k) { stock_open(s, who, &now); k = &now; }
        sources(&p, s, who, r, dev, k);
        if (!plan_make(&p, 0, 1)) {
            reason = "Missing ingredients";
            for (int i = 0; i < r->input_count; i++) { /* tell "too few" from "not good enough" */
                ingredient loose = r->inputs[i];
                loose.min_hardness = loose.min_flexibility = loose.min_conductivity = loose.min_heat_resist = loose.min_insulation = 0;
                if (ingredient_have(s, who, recipe, &r->inputs[i], dev, k) < r->inputs[i].count && ingredient_have(s, who, recipe, &loose, dev, k) >= r->inputs[i].count) reason = "A better material is needed";
            }
        }
    }
    if (why) *why = reason ? reason : "";
    return !reason;
}

/* --- results --- */

/* The skill is that of whoever set the work going, at a station too */
static float expected_quality(const sim *s, u32 who, const recipe_def *r, const piece *station, const item_stack inputs[6]) {
    float sum = 0, weight = 0;
    for (int i = 0; i < r->input_count; i++) {
        if (stack_empty(&inputs[i])) continue;
        const float w = r->inputs[i].role == 1 ? 2 : 1;
        sum += w * inputs[i].quality;
        weight += w;
    }
    const float input = weight > 0 ? sum / weight : 50;
    const int tier = station ? s->c->pieces[station->def].station_tier - r->station_tier : 0;
    const float skill = who < MAX_PLAYERS ? s->players[who].skill[r->skill < SKILL_COUNT ? r->skill : 0] : 0;
    return clampf(input * 0.6f + 15 + 0.25f * skill + 6 * (float)tier, 1, 100);
}

static void make_outputs(const content *c, const recipe_def *r, const item_stack inputs[6], float quality, item_stack out[3]) {
    u8 material = 0xff;
    for (int i = 0; i < r->input_count; i++) {
        if (r->inputs[i].role != 1 || stack_empty(&inputs[i])) continue;
        const int m = stack_material(c, &inputs[i]);
        material = (u8)(m < 0 ? 0xff : m);
        break;
    }
    for (int k = 0; k < 3; k++) {
        out[k] = EMPTY_STACK;
        if (k >= r->output_count || r->outputs[k].item >= c->item_count) continue;
        const item_def *const d = &c->items[r->outputs[k].item];
        /* Coarse steps keep things that stack in one stack */
        const int q = d->stack_max > 1 ? (int)(quality * 0.1f + 0.5f) * 10 : (int)(quality + 0.5f);
        out[k] = stack_make(c, r->outputs[k].item, r->outputs[k].count, q);
        if (d->material == 0xff) out[k].material = material;
        if (r->assembles && k == 0) {
            int n = 0;
            for (int i = 0; i < r->input_count; i++) {
                item_stack in = inputs[i];
                if (stack_empty(&in) && r->inputs[i].item != NONE16) in = stack_make(c, r->inputs[i].item, r->inputs[i].count, 50);
                if (stack_empty(&in) || c->items[in.item].kind != ITEM_PART) continue;
                for (int j = 0; j < in.count && j < r->inputs[i].count && n < STACK_PARTS; j++) out[k].parts[n++] = (part_ref){ in.item, in.material, in.quality };
            }
        }
        item_stats st;
        stack_stats(c, &out[k], &st);
        out[k].durability = (u16)st.v[STAT_durability];
        /* A new energy weapon comes with its cell full */
        if (d->ammo == NONE16 && st.v[STAT_energy_use] > 0) out[k].charge = (u16)minf(st.v[STAT_magazine], 65535);
    }
}

int recipe_preview(const sim *s, u32 who, int recipe, const u16 slots[6], u32 dev, const stock_list *k, item_stack *out) {
    *out = EMPTY_STACK;
    if (recipe < 0 || recipe >= s->c->recipe_count) return 0;
    const recipe_def *const r = &s->c->recipes[recipe];
    item_stack inputs[6], made[3];
    stock_list now;
    plan p;
    if (!k) { stock_open(s, who, &now); k = &now; }
    sources(&p, s, who, r, dev, k);
    const int ok = plan_make(&p, slots, 1);
    for (int i = 0; i < 6; i++) inputs[i] = ok && i < r->input_count ? plan_stack(&p, i) : EMPTY_STACK;
    const piece *const station = device_piece(s, place_of(s, r, dev));
    make_outputs(s->c, r, inputs, expected_quality(s, who, r, station, inputs), made);
    *out = made[0];
    return ok;
}

/* --- queues --- */

static void consume_unit(const recipe_def *r, item_stack inputs[6]) {
    for (int i = 0; i < r->input_count; i++) {
        if (stack_empty(&inputs[i])) continue;
        const int n = mini(r->inputs[i].count, inputs[i].count);
        inputs[i].count = (u16)(inputs[i].count - n);
        if (!inputs[i].count) inputs[i] = EMPTY_STACK;
    }
}

static void finish_unit(sim *s, u32 who, const recipe_def *r, item_stack inputs[6], u32 dev) {
    const piece *const station = device_piece(s, dev);
    const float spread = (rng_f(&s->rng) + rng_f(&s->rng) - 1) * 8;
    item_stack out[3];
    make_outputs(s->c, r, inputs, clampf(expected_quality(s, who, r, station, inputs) + spread, 1, 100), out);
    consume_unit(r, inputs);
    const vec3 at = station ? station->pos : s->players[who].body.pos;
    for (int k = 0; k < 3; k++) {
        if (stack_empty(&out[k])) continue;
        if (!station) { sim_emit_to(s, who, EV_CRAFTED, at, dev, out[k].item, (float)out[k].count); player_give(s, who, out[k]); continue; }
        sim_emit_by(s, who, EV_CRAFTED, at, dev, out[k].item, (float)out[k].count);
        const u16 crate = s->devices[dev].container;
        if (crate < MAX_CONTAINERS && s->containers[crate].used) slots_add(s->c, s->containers[crate].slot, s->containers[crate].slots, &out[k]);
        if (!stack_empty(&out[k])) drop_spawn(s, out[k], v3_add(at, yaw_rotate(v3(0, 0.9f, -1), station->yaw)), v3(0, 0, 0));
    }
    if (who < MAX_PLAYERS) s->players[who].stats.crafted++;
    if (r->skill < SKILL_COUNT) skill_gain(s, who, r->skill, clampf(0.4f + 0.04f * r->seconds, 0.4f, 2.5f));
}

static void refund(sim *s, u32 who, item_stack inputs[6]) {
    for (int i = 0; i < 6; i++) {
        player_give(s, who, inputs[i]);
        inputs[i] = EMPTY_STACK;
    }
}

static void clear_inputs(item_stack inputs[6]) { for (int i = 0; i < 6; i++) inputs[i] = EMPTY_STACK; }

static void hand_pop(player *p, int index) {
    memmove(&p->craft[index], &p->craft[index + 1], sizeof p->craft[0] * (size_t)(QUEUE_LEN - 1 - index));
    memset(&p->craft[QUEUE_LEN - 1], 0, sizeof p->craft[0]);
    clear_inputs(p->craft[QUEUE_LEN - 1].inputs);
}

static void device_pop(device *d, int index) {
    memmove(&d->queue[index], &d->queue[index + 1], sizeof d->queue[0] * (size_t)(QUEUE_LEN - 1 - index));
    memset(&d->queue[QUEUE_LEN - 1], 0, sizeof d->queue[0]);
    clear_inputs(d->queue[QUEUE_LEN - 1].inputs);
    if (index == 0) d->progress = 0;
}

static void fail(sim *s, u32 who, u32 recipe, const char *reason) {
    sim_event *const e = sim_emit_to(s, who, EV_CRAFT_FAILED, s->players[who].body.pos, recipe, 0, 0);
    snprintf(e->text, sizeof e->text, "%s", reason);
}

static void start(sim *s, u32 who, const sim_cmd *cmd) {
    player *const me = &s->players[who];
    const int recipe = (int)cmd->a;
    int batch = clampi((int)minf((float)cmd->n, MAX_BATCH), 1, MAX_BATCH);
    const char *reason = cmd->a < MAX_RECIPES ? blocked(s, who, recipe, cmd->b) : "Unknown recipe";
    if (reason) { fail(s, who, cmd->a, reason); return; }
    const recipe_def *const r = &s->c->recipes[recipe];
    item_stack inputs[6];
    clear_inputs(inputs);
    if (!me->cheats.craft_free) {
        stock_list k;
        plan p;
        stock_open(s, who, &k);
        sources(&p, s, who, r, cmd->b, &k);
        while (batch > 0 && !plan_make(&p, cmd->slots, batch)) batch--;
        if (!batch) {
            recipe_can(s, who, recipe, cmd->b, &k, &reason);
            fail(s, who, cmd->a, reason);
            return;
        }
        for (int i = 0; i < r->input_count; i++) inputs[i] = plan_stack(&p, i);
        for (int g = 0; g < r->input_count; g++)
            for (int i = 0; i < p.count; i++) if (p.take[g][i]) source_take(s, who, cmd->b, &p, i, p.take[g][i]);
    }
    if (place_of(s, r, cmd->b) == NONE32) {
        for (int i = 0; i < QUEUE_LEN; i++) {
            if (me->craft[i].count) continue;
            me->craft[i].recipe = (u16)recipe;
            me->craft[i].count = (u16)batch;
            me->craft[i].progress = 0;
            memcpy(me->craft[i].inputs, inputs, sizeof inputs);
            return;
        }
    }
    device *const d = &s->devices[cmd->b];
    for (int i = 0; i < QUEUE_LEN; i++) {
        if (d->queue[i].count) continue;
        if (i == 0) d->progress = 0;
        d->queue[i].recipe = (u16)recipe;
        d->queue[i].count = (u16)batch;
        d->queue[i].who = (u16)person_of(s, who);
        memcpy(d->queue[i].inputs, inputs, sizeof inputs);
        s->pieces[d->piece].on = 1; /* light the fire */
        s->network_dirty = 1;
        return;
    }
    refund(s, who, inputs);                      /* cannot happen: blocked() saw a free place in the queue */
}

void craft_command(sim *s, u32 who, const sim_cmd *cmd) {
    if (cmd->kind == CMD_CRAFT) { start(s, who, cmd); return; }
    if (cmd->kind != CMD_CRAFT_CANCEL || cmd->a >= QUEUE_LEN) return;
    player *const me = &s->players[who];
    const int i = (int)cmd->a;
    if (cmd->b == NONE32) {
        if (!me->craft[i].count) return;
        refund(s, who, me->craft[i].inputs);
        hand_pop(me, i);
    } else if (cmd->b < MAX_DEVICES && s->devices[cmd->b].used && s->devices[cmd->b].queue[i].count) {
        device *const d = &s->devices[cmd->b];
        const piece *const at = device_piece(s, cmd->b);
        /* The inputs go to whoever cancels: so it has to be the one who put them in, standing at the station */
        const u32 owner = d->queue[i].who;
        if (owner != person_of(s, who) && owner < MAX_PEOPLE && s->people[owner].used) { sim_message(s, who, "Somebody else's work"); return; }
        if (!at || v3_dist(at->pos, me->body.pos) > STATION_REACH) { sim_message(s, who, "Too far from the station"); return; }
        refund(s, who, d->queue[i].inputs);
        device_pop(d, i);
    }
}

void craft_tick(sim *s) {
    for (u32 who = 0; who < (u32)s->player_top; who++) {
        player *const p = &s->players[who];
        if (!player_active(s, who) || !p->craft[0].count || p->life.dead) continue;
        if (p->craft[0].recipe >= s->c->recipe_count) { refund(s, who, p->craft[0].inputs); hand_pop(p, 0); continue; }
        const recipe_def *const r = &s->c->recipes[p->craft[0].recipe];
        p->craft[0].progress += SIM_DT * (1 + 0.005f * p->skill[r->skill < SKILL_COUNT ? r->skill : 0]);
        if (p->craft[0].progress >= r->seconds || p->cheats.craft_free) {
            p->craft[0].progress = 0;
            finish_unit(s, who, r, p->craft[0].inputs, NONE32);
            if (!--p->craft[0].count) hand_pop(p, 0);
        }
    }
    for (int i = 0; i < s->device_top; i++) {
        device *const d = &s->devices[i];
        if (!d->used || !d->queue[0].count) continue;
        const piece *const at = device_piece(s, (u32)i);
        if (!at || d->queue[0].recipe >= s->c->recipe_count) continue;
        const recipe_def *const r = &s->c->recipes[d->queue[0].recipe];
        /* Whoever set it going lends their skill for as long as they have a slot, in the world or not */
        const u32 worker = d->queue[0].who, who = worker < MAX_PEOPLE && s->people[worker].used ? s->people[worker].slot : NOBODY;
        const int free_work = who < MAX_PLAYERS && s->players[who].cheats.craft_free;
        if (!at->on) continue;
        /* Fire has to burn: what is still hot after it went out cooks nothing */
        if (r->temperature > 0 && d->starved && s->c->pieces[at->def].power >= 0 && !free_work) continue;
        if (r->temperature > 0 && d->temperature < r->temperature * 0.98f && !free_work) continue;
        if (d->starved && s->c->pieces[at->def].water < 0) continue;
        float speed = 1 + 0.25f * (float)maxi(s->c->pieces[at->def].station_tier - r->station_tier, 0);
        if (r->power > 0 || s->c->pieces[at->def].power < 0) speed *= d->active ? clampf(d->satisfied, 0, 1) : 0;
        d->progress += SIM_DT * speed;
        if (d->progress < r->seconds && !free_work) continue;
        d->progress = 0;
        finish_unit(s, who, r, d->queue[0].inputs, (u32)i);
        if (s->rules.online && worker < MAX_PEOPLE) { d->user = (u16)(worker + 1); d->held = (u32)s->tick + STATION_HOLD; }
        if (!--d->queue[0].count) device_pop(d, 0);
    }
}
