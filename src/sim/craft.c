/* Crafting: choosing ingredients, queues in the hand and at stations, and what comes out. */
#include "sim/sim.h"

enum { MAX_BATCH = 99, SOLVE_STEPS = 256 };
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

void skill_gain(sim *s, skill_kind k, float gain) {
    float *const v = &s->player.skill[k];
    const float before = *v;
    *v = clampf(before + gain * (1 - before / 110), 0, 100);
    if ((int)(*v / 5) > (int)(before / 5)) sim_emit(s, EV_SKILL_UP, s->player.body.pos, (u32)k, (u16)k, *v);
}

int recipe_known(const sim *s, int recipe) {
    if (recipe < 0 || recipe >= s->c->recipe_count) return 0;
    const u16 r = s->c->recipes[recipe].research;
    return s->cheats.craft_free || r == NONE16 || (r < MAX_RESEARCH && s->known[r] == 1);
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

typedef struct plan {
    const content *c;
    const recipe_def *r;
    const item_stack *bag;
    const u16 *slots;                  /* wishes of the player, may be 0 */
    int batch, steps;
    u8 order[6];
    int left[BAG_SLOTS];
    u16 take[6][BAG_SLOTS];
} plan;

static float slot_cost(const content *c, const item_stack *st) {
    const int m = stack_material(c, st);
    float cost = (float)c->items[st->item].era * 1000 + st->quality * 0.05f;
    if (m >= 0) {
        const material_def *const d = &c->materials[m];
        cost += 10 * (d->hardness + d->flexibility + d->conductivity + d->heat_resist + d->insulation);
    }
    return cost;
}

/* One ingredient is one kind of thing: only quality and wear may differ. They average out in the queue. */
static int same_kind(const item_stack *a, const item_stack *b) {
    if (a->item != b->item || a->material != b->material || a->flags != b->flags || a->charge != b->charge) return 0;
    for (int i = 0; i < STACK_PARTS; i++)
        if (a->parts[i].item != NONE16 || b->parts[i].item != NONE16) return stack_same(a, b);
    return 1;
}

static int solve(plan *p, int depth) {
    if (depth == p->r->input_count) return 1;
    if (--p->steps < 0) return 0;
    const int g = p->order[depth];
    const ingredient *const in = &p->r->inputs[g];
    const int need = in->count * p->batch;
    const u16 wish = p->slots ? p->slots[g] : NONE16;
    u64 tried = 0;
    for (;;) {
        int lead = -1;
        float best = 0;
        for (int i = 0; i < BAG_SLOTS; i++) {
            if (tried >> i & 1 || p->left[i] <= 0 || !ingredient_matches(p->c, in, &p->bag[i])) continue;
            const float cost = i == wish ? -1 : slot_cost(p->c, &p->bag[i]);
            if (lead < 0 || cost < best) { lead = i; best = cost; }
        }
        if (lead < 0) return 0;
        int total = 0;
        for (int i = 0; i < BAG_SLOTS; i++)
            if (p->left[i] > 0 && !stack_empty(&p->bag[i]) && same_kind(&p->bag[lead], &p->bag[i])) { total += p->left[i]; tried |= 1ull << i; }
        if (total < need) continue;
        int want = need;
        for (int k = -1; k < BAG_SLOTS && want; k++) { /* the leader first, then the rest of its kind */
            const int i = k < 0 ? lead : k;
            if (k == lead || p->left[i] <= 0 || stack_empty(&p->bag[i]) || !same_kind(&p->bag[lead], &p->bag[i])) continue;
            const int n = mini(want, p->left[i]);
            p->take[g][i] = (u16)n;
            p->left[i] -= n;
            want -= n;
        }
        if (solve(p, depth + 1)) return 1;
        for (int i = 0; i < BAG_SLOTS; i++) { p->left[i] += p->take[g][i]; p->take[g][i] = 0; }
    }
}

static int plan_make(plan *p, const sim *s, const recipe_def *r, const u16 *slots, int batch) {
    memset(p, 0, sizeof *p);
    p->c = s->c; p->r = r; p->bag = s->player.bag; p->slots = slots; p->batch = batch; p->steps = SOLVE_STEPS;
    int n = 0;
    for (int pass = 0; pass < 2; pass++) /* exact items first: they have no alternative */
        for (int i = 0; i < r->input_count; i++)
            if ((r->inputs[i].item == NONE16) == pass) p->order[n++] = (u8)i;
    for (int i = 0; i < BAG_SLOTS; i++) p->left[i] = stack_empty(&p->bag[i]) ? 0 : p->bag[i].count;
    return solve(p, 0);
}

/* What the plan takes for ingredient g, as one stack */
static item_stack plan_stack(const plan *p, int g) {
    item_stack out = EMPTY_STACK;
    u32 count = 0, quality = 0, wear = 0;
    for (int i = 0; i < BAG_SLOTS; i++) {
        const u32 n = p->take[g][i];
        if (!n) continue;
        if (!count) out = p->bag[i];
        count += n;
        quality += n * p->bag[i].quality;
        wear += n * p->bag[i].durability;
    }
    if (!count) return EMPTY_STACK;
    out.count = (u16)count;
    out.quality = (u8)(quality / count);
    out.durability = (u16)(wear / count);
    return out;
}

/* --- rules --- */

static const piece *device_piece(const sim *s, u32 dev) {
    if (dev >= MAX_DEVICES || !s->devices[dev].used) return 0;
    const u32 p = s->devices[dev].piece;
    return p < MAX_PIECES && s->pieces[p].used && s->pieces[p].def < s->c->piece_count ? &s->pieces[p] : 0;
}

/* Everything but the ingredients */
static const char *blocked(const sim *s, int recipe, u32 dev) {
    if (recipe < 0 || recipe >= s->c->recipe_count) return "Unknown recipe";
    if (!recipe_known(s, recipe)) return "Not researched yet";
    if (s->player.life.dead) return "You are dead";
    const recipe_def *const r = &s->c->recipes[recipe];
    if (r->station == STATION_HAND) return s->player.craft[QUEUE_LEN - 1].count ? "The queue is full" : 0;
    if (s->cheats.craft_free && dev == NONE32) return s->player.craft[QUEUE_LEN - 1].count ? "The queue is full" : 0;
    const piece *const p = device_piece(s, dev);
    if (!p) return station_reason[r->station < STATION_COUNT ? r->station : 0];
    const piece_def *const d = &s->c->pieces[p->def];
    if (d->station != r->station) return station_reason[r->station < STATION_COUNT ? r->station : 0];
    if (d->station_tier < r->station_tier) return "Needs a better station";
    if (r->temperature > 0 && d->max_temperature < r->temperature) return "This station does not get hot enough";
    if (v3_dist(p->pos, s->player.body.pos) > STATION_REACH) return "Too far from the station";
    if (s->devices[dev].queue[QUEUE_LEN - 1].count) return "The queue is full";
    return 0;
}

int recipe_can(const sim *s, int recipe, u32 dev, const char **why) {
    const char *reason = blocked(s, recipe, dev);
    if (!reason && !s->cheats.craft_free) {
        const recipe_def *const r = &s->c->recipes[recipe];
        plan p;
        if (!plan_make(&p, s, r, 0, 1)) {
            reason = "Missing ingredients";
            for (int i = 0; i < r->input_count; i++) { /* tell "too few" from "not good enough" */
                ingredient loose = r->inputs[i];
                loose.min_hardness = loose.min_flexibility = loose.min_conductivity = loose.min_heat_resist = loose.min_insulation = 0;
                int good = 0, any = 0;
                for (int k = 0; k < BAG_SLOTS; k++) {
                    good += ingredient_matches(s->c, &r->inputs[i], &s->player.bag[k]) ? s->player.bag[k].count : 0;
                    any += ingredient_matches(s->c, &loose, &s->player.bag[k]) ? s->player.bag[k].count : 0;
                }
                if (good < r->inputs[i].count && any >= r->inputs[i].count) reason = "A better material is needed";
            }
        }
    }
    if (why) *why = reason ? reason : "";
    return !reason;
}

/* --- results --- */

static float expected_quality(const sim *s, const recipe_def *r, const piece *station, const item_stack inputs[6]) {
    float sum = 0, weight = 0;
    for (int i = 0; i < r->input_count; i++) {
        if (stack_empty(&inputs[i])) continue;
        const float w = r->inputs[i].role == 1 ? 2 : 1;
        sum += w * inputs[i].quality;
        weight += w;
    }
    const float input = weight > 0 ? sum / weight : 50;
    const int tier = station ? s->c->pieces[station->def].station_tier - r->station_tier : 0;
    return clampf(input * 0.6f + 15 + 0.25f * s->player.skill[r->skill < SKILL_COUNT ? r->skill : 0] + 6 * (float)tier, 1, 100);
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

int recipe_preview(const sim *s, int recipe, const u16 slots[6], u32 dev, item_stack *out) {
    *out = EMPTY_STACK;
    if (recipe < 0 || recipe >= s->c->recipe_count) return 0;
    const recipe_def *const r = &s->c->recipes[recipe];
    item_stack inputs[6], made[3];
    plan p;
    const int ok = plan_make(&p, s, r, slots, 1);
    for (int i = 0; i < 6; i++) inputs[i] = ok && i < r->input_count ? plan_stack(&p, i) : EMPTY_STACK;
    const piece *const station = r->station == STATION_HAND ? 0 : device_piece(s, dev);
    make_outputs(s->c, r, inputs, expected_quality(s, r, station, inputs), made);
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

static void finish_unit(sim *s, const recipe_def *r, item_stack inputs[6], u32 dev) {
    const piece *const station = device_piece(s, dev);
    const float spread = (rng_f(&s->rng) + rng_f(&s->rng) - 1) * 8;
    item_stack out[3];
    make_outputs(s->c, r, inputs, clampf(expected_quality(s, r, station, inputs) + spread, 1, 100), out);
    consume_unit(r, inputs);
    const vec3 at = station ? station->pos : s->player.body.pos;
    for (int k = 0; k < 3; k++) {
        if (stack_empty(&out[k])) continue;
        sim_emit(s, EV_CRAFTED, at, dev, out[k].item, (float)out[k].count);
        if (!station) { player_give(s, out[k]); continue; }
        const u16 crate = s->devices[dev].container;
        if (crate < MAX_CONTAINERS && s->containers[crate].used) slots_add(s->c, s->containers[crate].slot, s->containers[crate].slots, &out[k]);
        if (!stack_empty(&out[k])) drop_spawn(s, out[k], v3_add(at, yaw_rotate(v3(0, 0.9f, -1), station->yaw)), v3(0, 0, 0));
    }
    s->stats.crafted++;
    if (r->skill < SKILL_COUNT) skill_gain(s, r->skill, clampf(0.4f + 0.04f * r->seconds, 0.4f, 2.5f));
}

static void refund(sim *s, item_stack inputs[6]) {
    for (int i = 0; i < 6; i++) {
        player_give(s, inputs[i]);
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

static void start(sim *s, const sim_cmd *cmd) {
    const int recipe = (int)cmd->a;
    int batch = clampi((int)minf((float)cmd->n, MAX_BATCH), 1, MAX_BATCH);
    const char *reason = cmd->a < MAX_RECIPES ? blocked(s, recipe, cmd->b) : "Unknown recipe";
    if (reason) { memcpy(sim_emit(s, EV_CRAFT_FAILED, s->player.body.pos, cmd->a, 0, 0)->text, reason, strlen(reason) + 1); return; }
    const recipe_def *const r = &s->c->recipes[recipe];
    item_stack inputs[6];
    clear_inputs(inputs);
    if (!s->cheats.craft_free) {
        plan p;
        while (batch > 0 && !plan_make(&p, s, r, cmd->slots, batch)) batch--;
        if (!batch) {
            recipe_can(s, recipe, cmd->b, &reason);
            memcpy(sim_emit(s, EV_CRAFT_FAILED, s->player.body.pos, cmd->a, 0, 0)->text, reason, strlen(reason) + 1);
            return;
        }
        for (int i = 0; i < r->input_count; i++) inputs[i] = plan_stack(&p, i);
        for (int g = 0; g < r->input_count; g++)
            for (int i = 0; i < BAG_SLOTS; i++) {
                item_stack *const st = &s->player.bag[i];
                if (!p.take[g][i]) continue;
                st->count = (u16)(st->count - p.take[g][i]);
                if (!st->count) *st = EMPTY_STACK;
            }
    }
    if (r->station == STATION_HAND || cmd->b == NONE32) {
        for (int i = 0; i < QUEUE_LEN; i++) {
            if (s->player.craft[i].count) continue;
            s->player.craft[i].recipe = (u16)recipe;
            s->player.craft[i].count = (u16)batch;
            s->player.craft[i].progress = 0;
            memcpy(s->player.craft[i].inputs, inputs, sizeof inputs);
            return;
        }
    }
    device *const d = &s->devices[cmd->b];
    for (int i = 0; i < QUEUE_LEN; i++) {
        if (d->queue[i].count) continue;
        if (i == 0) d->progress = 0;
        d->queue[i].recipe = (u16)recipe;
        d->queue[i].count = (u16)batch;
        memcpy(d->queue[i].inputs, inputs, sizeof inputs);
        s->pieces[d->piece].on = 1; /* light the fire */
        s->network_dirty = 1;
        return;
    }
}

void craft_command(sim *s, const sim_cmd *cmd) {
    if (cmd->kind == CMD_CRAFT) { start(s, cmd); return; }
    if (cmd->kind != CMD_CRAFT_CANCEL || cmd->a >= QUEUE_LEN) return;
    const int i = (int)cmd->a;
    if (cmd->b == NONE32) {
        if (!s->player.craft[i].count) return;
        refund(s, s->player.craft[i].inputs);
        hand_pop(&s->player, i);
    } else if (cmd->b < MAX_DEVICES && s->devices[cmd->b].used && s->devices[cmd->b].queue[i].count) {
        refund(s, s->devices[cmd->b].queue[i].inputs);
        device_pop(&s->devices[cmd->b], i);
    }
}

void craft_tick(sim *s) {
    player *const p = &s->player;
    if (p->craft[0].count && !p->life.dead) {
        if (p->craft[0].recipe >= s->c->recipe_count) { refund(s, p->craft[0].inputs); hand_pop(p, 0); return; }
        const recipe_def *const r = &s->c->recipes[p->craft[0].recipe];
        p->craft[0].progress += SIM_DT * (1 + 0.005f * p->skill[r->skill < SKILL_COUNT ? r->skill : 0]);
        if (p->craft[0].progress >= r->seconds || s->cheats.craft_free) {
            p->craft[0].progress = 0;
            finish_unit(s, r, p->craft[0].inputs, NONE32);
            if (!--p->craft[0].count) hand_pop(p, 0);
        }
    }
    for (int i = 0; i < s->device_top; i++) {
        device *const d = &s->devices[i];
        if (!d->used || !d->queue[0].count) continue;
        const piece *const at = device_piece(s, (u32)i);
        if (!at || d->queue[0].recipe >= s->c->recipe_count) continue;
        const recipe_def *const r = &s->c->recipes[d->queue[0].recipe];
        if (r->temperature > 0 && d->temperature < r->temperature * 0.98f && !s->cheats.craft_free) continue;
        if (d->starved && s->c->pieces[at->def].water < 0) continue;
        float speed = 1 + 0.25f * (float)maxi(s->c->pieces[at->def].station_tier - r->station_tier, 0);
        if (r->power > 0 || s->c->pieces[at->def].power < 0) speed *= d->active ? clampf(d->satisfied, 0, 1) : 0;
        d->progress += SIM_DT * speed;
        if (d->progress < r->seconds && !s->cheats.craft_free) continue;
        d->progress = 0;
        finish_unit(s, r, d->queue[0].inputs, (u32)i);
        if (!--d->queue[0].count) device_pop(d, 0);
    }
}
