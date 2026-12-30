/* Trees, ore, plants: harvesting, stumps and growing back. */
#include "sim/sim.h"
#include <stdlib.h>

enum { SWEEP = 64 }; /* ticks to look at every node once */
#define HOUR_SECONDS (DAY_SECONDS / 24)

static const node_def *def_of(const sim *s, u32 node) { return &s->c->nodes[s->layout->nodes[node].type]; }
static float full_hp(const sim *s, u32 node) { return maxf(def_of(s, node)->hp * s->layout->nodes[node].scale, 0.1f); }

/* Rocks and logs that lean with their slope: physics boxes only turn about the upright axis, so theirs are cut into steps
 * once, when the bodies are made, and kept for as long as the bodies may come and go */
struct node_lean { u32 first; u16 count; };
#define STEP_LEAST 0.2f                 /* metres the edge of an upright box may be off. Less is not worth more boxes */

static int lean_boxes_of(const sim *s, int i, box *out, int max) {
    const node_spawn *const at = &s->layout->nodes[i];
    const node_def *const d = &s->c->nodes[at->type];
    if (d->model >= s->c->model_count || !s->c->models[d->model].box_count) return 0;
    const vec3 up = node_up(s->ground, at, s->c);
    if (up.y == 1) return 0;
    const model_def *const m = &s->c->models[d->model];
    float reach = 0;
    for (int k = 0; k < m->box_count; k++) { const box *const b = &s->c->boxes[m->box_first + k]; reach = maxf(reach, maxf(b->half.x, b->half.z)); }
    if (reach * at->scale * sqrtf(1 - up.y * up.y) < STEP_LEAST) return 0;
    return prop_boxes(&(prop){ .yaw = at->yaw, .scale = at->scale, .up = up }, &s->c->boxes[m->box_first], m->box_count, out, max);
}
/* Without `out` it counts them, with it they are written there. `first`: the place of out[0] in s->lean_boxes */
int node_lean_boxes(sim *s, box *out, int first) {
    int n = 0;
    if (!out) {
        free(s->node_leans); s->node_leans = 0;
        for (int i = 0; i < s->layout->node_count; i++) {
            const int count = lean_boxes_of(s, i, 0, 0);
            if (!count) continue;
            if (!s->node_leans && !(s->node_leans = calloc((size_t)s->layout->node_count, sizeof *s->node_leans))) die("out of memory");
            s->node_leans[i].count = (u16)count; n += count;
        }
        return n;
    }
    if (s->node_leans) for (int i = 0; i < s->layout->node_count; i++) {
        if (!s->node_leans[i].count) continue;
        s->node_leans[i].first = (u32)(first + n);
        n += lean_boxes_of(s, i, out + n, s->node_leans[i].count);
    }
    return n;
}

void node_add_body(sim *s, u32 node) {
    node_state *const n = &s->nodes[node];
    const node_spawn *const at = &s->layout->nodes[node];
    const node_def *const d = def_of(s, node);
    const u16 model = n->gone ? d->stump_model : d->model;
    n->body = PHYS_NONE;
    if (model >= s->c->model_count || n->gone == NODE_CLEARED) return;
    const model_def *const m = &s->c->models[model];
    const struct node_lean lean = s->node_leans && model == d->model ? s->node_leans[node] : (struct node_lean){ 0 };
    n->body = phys_add(s->phys, BODY_NODE, node, at->pos, at->yaw, at->scale, lean.count ? s->lean_boxes + lean.first : &s->c->boxes[m->box_first], lean.count ? lean.count : m->box_count);
}

/* Plants and pebbles are bodies without boxes: they block nothing, but can be looked at and hit. The first one on the ray or -1 */
int node_soft_hit(const sim *s, vec3 origin, vec3 dir, float max_t, float *t) {
    const float radius = 0.4f, height = 0.25f;
    u32 bodies[64];
    const int n = phys_sphere(s->phys, v3_mad(origin, dir, max_t * 0.5f), max_t * 0.5f + radius + height, BODY_BIT(BODY_NODE), bodies, COUNT(bodies));
    int best = -1;
    for (int i = 0; i < n; i++) {
        const phys_body *const b = phys_get(s->phys, bodies[i]);
        if (!b || b->box_count) continue;
        const vec3 m = v3_sub(v3_add(b->pos, v3(0, height, 0)), origin);
        const float along = v3_dot(m, dir), off2 = v3_dot(m, m) - along * along;
        if (along < 0 || off2 > radius * radius) continue;
        const float at = maxf(along - sqrtf(radius * radius - off2), 0);
        if (at > max_t || (at == max_t && best >= 0)) continue;
        max_t = *t = at;
        best = (int)b->owner;
    }
    return best;
}

static void deplete(sim *s, u32 who, u32 node) {
    node_state *const n = &s->nodes[node];
    const node_def *const d = def_of(s, node);
    if (n->body != PHYS_NONE) phys_remove(s->phys, n->body);
    n->gone = 1;
    n->hp = 0;
    n->respawn = d->respawn_hours * HOUR_SECONDS;
    node_add_body(s, node);
    if (who < MAX_PLAYERS) s->players[who].stats.harvested++;
    sim_emit_by(s, who, EV_NODE_GONE, s->layout->nodes[node].pos, node, s->layout->nodes[node].type, 0);
}

/* Fractions become chances, so the average is exact. What is more than he can carry stays lying where it was cut, to be
 * fetched: a big tree is more wood than one man's load, and nobody crawls home for having felled it. He is told when
 * his load is full and, with `last`, when the tree is down */
static void give(sim *s, u32 who, u32 node, const amount *list, int n, float factor, int last) {
    player *const p = &s->players[who];
    const vec3 foot = s->layout->nodes[node].pos, lies = v3(lerpf(foot.x, p->body.pos.x, 0.5f), maxf(foot.y, p->body.pos.y) + 0.4f, lerpf(foot.z, p->body.pos.z, 0.5f));
    for (int i = 0; i < n; i++) {
        if (!list[i].count || list[i].item >= s->c->item_count) continue;
        const int k = (int)((float)list[i].count * factor + rng_f(&s->rng));
        if (k <= 0) continue;
        item_stack st = stack_make(s->c, list[i].item, k, 50);
        item_stats of;
        stack_stats(s->c, &st, &of);
        const float each = of.v[STAT_weight], spare = p->carry_max - p->carry_weight;
        const int fits = each > 0 ? clampi((int)(spare / each + 1e-3f), 0, st.count) : st.count;
        item_stack rest = st;
        st.count = fits; rest.count -= fits;
        if (fits) { player_give(s, who, st); p->carry_weight += each * (float)fits; }   /* the weight is added up once a tick: the next of the list comes before that */
        if (!rest.count) continue;
        drop_spawn(s, rest, lies, v3(0, 0, 0));
        if (spare >= each || last) sim_message(s, who, "You carry all you can. The rest lies there to be fetched");
    }
}

static float gather_bonus(const sim *s, u32 who) { return 1 + 0.005f * s->players[who].skill[SKILL_GATHERING]; }

/* A dead tree gives sticks to bare hands, down to half of it: one branch costs the wood of one weak blow */
int node_branches(const sim *s, u32 node) {
    const node_def *const d = def_of(s, node);
    return d->branches && !s->nodes[node].gone && s->nodes[node].hp - 1 >= full_hp(s, node) * 0.5f;
}
static void break_branch(sim *s, u32 who, u32 node) {
    const player *const p = &s->players[who];
    if (p->doing == DOING_PICKUP || p->swing > 0 || player_rests(p)) return;      /* one after the other */
    if (!node_branches(s, node)) { sim_message(s, who, "The branches within reach are gone. An axe gets the rest"); return; }
    s->nodes[node].hp -= 1;
    sim_emit_by(s, who, EV_HIT_NODE, p->target.pos, node, s->layout->nodes[node].type, 0.3f);
    player_give(s, who, stack_make(s->c, def_of(s, node)->finish[0].item, 1, 50));
    skill_gain(s, who, SKILL_GATHERING, 0.05f);
}

int node_pick(sim *s, u32 who, u32 node) {
    if (node >= (u32)s->layout->node_count || s->nodes[node].gone) return 0;
    const node_def *const d = def_of(s, node);
    if (d->branches && d->finish[0].count) { break_branch(s, who, node); return 0; }
    if (!d->pickup) {
        /* With the right thing in hand it is only the wrong button */
        const item_stack *const held = &s->players[who].bag[s->players[who].hotbar];
        item_stats v = { 0 };
        if (!stack_empty(held)) stack_stats(s->c, held, &v);
        const float power = v.v[d->tool <= TOOL_HAMMER ? STAT_chop + d->tool : STAT_cut];
        if (!d->min_power || power * 1.15f >= (float)d->min_power) sim_message(s, who, "%s: use the left mouse button", d->name);
        else sim_message(s, who, "%s: needs a tool that can %s", d->name, tool_names[d->tool < TOOL_KIND_COUNT ? d->tool : 0]);
        return 0;
    }
    deplete(s, who, node);
    give(s, who, node, d->yield, 4, 1, 1);
    give(s, who, node, d->finish, 3, 1, 1);
    skill_gain(s, who, SKILL_GATHERING, 0.15f);
    return 1;
}

void node_hit(sim *s, u32 who, u32 node, const item_stats *tool, vec3 at) {
    if (who >= MAX_PLAYERS || node >= (u32)s->layout->node_count || s->nodes[node].gone) return;
    const node_def *const d = def_of(s, node);
    if (d->pickup) { node_pick(s, who, node); return; }
    /* No stat of its own for wire tools: cutters do that job */
    const int stat = d->tool <= TOOL_HAMMER ? STAT_chop + d->tool : STAT_cut;
    float power = tool->v[stat];
    if (d->min_power == 0) power = maxf(power, 0.3f); /* bare hands get a little */
    const u16 type = s->layout->nodes[node].type;
    if (power <= 0 || power * 1.15f < (float)d->min_power) { /* poor work on the right tool still counts */
        sim_emit_by(s, who, EV_HIT_NODE, at, node, type, 0);
        sim_message(s, who, power <= 0 ? "%s: needs a tool that can %s" : "%s: needs a better tool to %s", d->name, tool_names[d->tool < TOOL_KIND_COUNT ? d->tool : 0]);
        return;
    }
    node_state *const n = &s->nodes[node];
    const float dealt = minf(power, n->hp); /* the last blow yields only for what was left */
    n->hp -= power;
    sim_emit_by(s, who, EV_HIT_NODE, at, node, type, power);
    give(s, who, node, d->yield, 4, dealt * gather_bonus(s, who), 0);
    skill_gain(s, who, SKILL_GATHERING, 0.12f);
    if (n->hp > 0) return;
    deplete(s, who, node);
    give(s, who, node, d->finish, 3, gather_bonus(s, who), 1);
}

/* No plant and nothing to pick up stays where a floor or a wall stands now, up to the height of a man's chest: reeds
 * would grow through a foundation. It comes back some time after the piece is gone, like anywhere */
static void cover(sim *s, u32 node) {
    static const box space = { { 0, 0.7f, 0 }, { 0.25f, 0.8f, 0.25f } };
    const u16 model = def_of(s, node)->model;
    if (s->nodes[node].gone || (!def_of(s, node)->pickup && (model >= s->c->model_count || s->c->models[model].box_count))) return;
    u32 on[8];
    const int n = phys_overlap(s->phys, s->layout->nodes[node].pos, 0, &space, 1, BODY_BIT(BODY_PIECE), 0, on, COUNT(on));
    for (int i = 0; i < n; i++) {
        const piece *const p = &s->pieces[phys_get(s->phys, on[i])->owner];
        if (s->c->pieces[p->def].shape != SHAPE_DOOR) { deplete(s, NOBODY, node); return; }      /* a door swings over it */
    }
}
void nodes_cover(sim *s, u32 at) {
    u32 near[64];
    const int n = s->pieces[at].body == PHYS_NONE ? 0 : phys_sphere(s->phys, s->pieces[at].pos, 6, BODY_BIT(BODY_NODE), near, COUNT(near));
    for (int i = 0; i < n; i++) near[i] = phys_get(s->phys, near[i])->owner;       /* covering one changes the bodies */
    for (int i = 0; i < n; i++) cover(s, near[i]);
}
/* Whether a tree or a rock stands in something built: in a room, or with its crown through the roof */
static int through_built(const sim *s, u32 node) {
    const node_def *const d = def_of(s, node);
    const node_spawn *const at = &s->layout->nodes[node];
    if (d->model >= s->c->model_count || !s->c->models[d->model].box_count) return 0;
    float tall = s->c->models[d->model].height * at->scale * 1.25f, wide = 0.3f * tall;      /* the box is the trunk only */
    for (int k = 0; k < DECOR_COUNT; k++) if (decor_trees[k].node && !strcmp(decor_trees[k].node, d->id)) { tall = decor_trees[k].tall * at->scale; wide = 0.6f * decor_trees[k].wide * at->scale; }
    wide = clampf(wide, 0.8f, 1.8f);
    const box space = { { 0, tall * 0.5f, 0 }, { wide, tall * 0.5f, wide } };
    u32 on[1];
    return phys_overlap(s->phys, at->pos, 0, &space, 1, BODY_BIT(BODY_PIECE), 0, on, 1) > 0;
}
/* A tree or a rock the game has not seen before may stand where somebody has built since. It is cleared away without
 * a stump, and comes back when what is built there is gone */
static void clear_away(sim *s, u32 node) {
    node_state *const n = &s->nodes[node];
    if (n->gone || !through_built(s, node)) return;
    if (n->body != PHYS_NONE) phys_remove(s->phys, n->body);
    *n = (node_state){ .respawn = def_of(s, node)->respawn_hours * HOUR_SECONDS, .body = PHYS_NONE, .gone = NODE_CLEARED };
}
/* After loading: an older save may have a base where this version put something to pick up, or grew a tree */
void nodes_cover_all(sim *s) {
    const int count = s->layout->node_count;
    for (int i = clampi(s->nodes_known, 0, count); i < count; i++) clear_away(s, (u32)i);
    s->nodes_known = count;
    for (int i = 0; i < count; i++) cover(s, (u32)i);
}

void nodes_tick(sim *s) {
    const int count = s->layout->node_count, chunk = (count + SWEEP - 1) / SWEEP, first = (int)(s->tick % SWEEP) * chunk;
    const float dt = SWEEP * SIM_DT * sim_rate(s);
    for (int i = first; i < mini(first + chunk, count); i++) {
        node_state *const n = &s->nodes[i];
        if (!n->gone || def_of(s, (u32)i)->respawn_hours <= 0) continue; /* 0 hours: gone for good */
        n->respawn -= dt;
        if (n->respawn > 0) continue;
        /* Not inside a base, no crown through a roof, and not on top of anybody */
        const vec3 pos = s->layout->nodes[i].pos;
        u32 near[1];
        if (player_near(s, pos, 15) || phys_sphere(s->phys, pos, 3, BODY_BIT(BODY_PIECE), near, 1) > 0 || through_built(s, (u32)i)) { n->respawn = 30; continue; }
        if (n->body != PHYS_NONE) phys_remove(s->phys, n->body);
        n->body = PHYS_NONE;
        n->gone = 0;
        n->respawn = 0;
        n->hp = full_hp(s, (u32)i);
        node_add_body(s, (u32)i);
    }
}
