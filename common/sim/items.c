/* Item stacks: stats, merging, moving, parts, repair, salvage, drops, weight and spoilage. */
#include "sim/sim.h"

enum { FRESH = 1000, SPOIL_PERIOD = 600, REMAINS_PERIOD = SIM_HZ, REPAIR_UNITS = 3 }; /* food keeps its freshness in `durability` */
#define DROP_LIFE 3600.0f
#define LITTER_LIFE 90.0f       /* what a stranger throws onto somebody's base lies this long */
enum { DROPS_EACH = 64 };       /* online: so many things thrown down by one person lie about at a time */
#define DROP_GRAVITY 12.0f

/* --- stats --- */

static float scale10(float property, float lo, float hi) { return lerpf(lo, hi, clampf(property * 0.1f, 0, 1)); }

/* Properties around 4 to 5 are neutral, so the numbers in the data describe an item of a middling material. */
static void apply_material(item_stats *o, const item_def *d, const material_def *m) {
    float *const v = o->v;
    const float hard = scale10(m->hardness, 0.55f, 1.6f), flex = scale10(m->flexibility, 0.65f, 1.45f), heavy = scale10(m->density, 0.45f, 1.65f);
    const float conduct = scale10(m->conductivity, 0.7f, 1.45f), insulate = scale10(m->insulation, 0.55f, 1.6f), heat = scale10(m->heat_resist, 0.65f, 1.45f);
    float damage = hard, tough = hard * 0.75f + flex * 0.25f;
    if (d->attack == ATTACK_BOW || (d->kind == ITEM_PART && (d->part == PART_HAFT || d->part == PART_GRIP))) {
        damage = flex;
        tough = hard * 0.3f + flex * 0.7f;
    } else if (d->attack == ATTACK_GUN || d->part == PART_BARREL || d->part == PART_RECEIVER) {
        damage = 0.7f + 0.3f * hard;
        tough = hard * 0.6f + heat * 0.4f;
    } else if (d->attack == ATTACK_BEAM || d->part == PART_CELL) {
        damage = 0.6f + 0.4f * conduct;
        tough = hard * 0.4f + heat * 0.6f;
    } else if (d->damage_type == DMG_BLUNT) {
        damage = heavy * 0.65f + hard * 0.35f;
    }
    v[STAT_damage] *= damage;
    v[STAT_durability] *= tough;
    if (d->attack == ATTACK_BOW) { v[STAT_velocity] *= flex; v[STAT_range] *= flex; }
    if (d->attack == ATTACK_MELEE) v[STAT_rate] /= 0.7f + 0.3f * heavy;
    for (int i = STAT_chop; i <= STAT_hammer; i++) v[i] *= hard;
    v[STAT_spread] /= 0.7f + 0.3f * hard;
    v[STAT_energy_use] /= conduct;
    v[STAT_armor] *= hard;
    v[STAT_cold] *= insulate;
    v[STAT_heat] *= insulate * 0.4f + heat * 0.6f;
    v[STAT_radiation] *= heavy;
    v[STAT_carry] *= 0.6f + 0.4f * flex;
    v[STAT_weight] *= heavy;
}

static void apply_quality(item_stats *o, int quality) {
    static const u8 up[] = { STAT_damage, STAT_range, STAT_velocity, STAT_penetration, STAT_chop, STAT_mine, STAT_cut, STAT_dig, STAT_hammer, STAT_armor,
                             STAT_cold, STAT_heat, STAT_water, STAT_dust, STAT_toxin, STAT_radiation, STAT_carry, STAT_light, STAT_durability };
    static const u8 down[] = { STAT_spread, STAT_recoil, STAT_reload, STAT_energy_use };
    const float q = 0.7f + 0.007f * (float)mini(quality, 100);
    for (size_t i = 0; i < COUNT(up); i++) o->v[up[i]] *= q;
    for (size_t i = 0; i < COUNT(down); i++) o->v[down[i]] /= q;
}

/* An item whose definition fixes the material already has that material in its numbers. */
static void single_stats(const content *c, int item, int material, int quality, item_stats *out) {
    const item_def *const d = &c->items[item];
    *out = d->stats;
    if (d->material == 0xff && material < c->material_count) apply_material(out, d, &c->materials[material]);
    apply_quality(out, quality);
}

void stack_stats(const content *c, const item_stack *s, item_stats *out) {
    if (stack_empty(s) || s->item >= c->item_count) { memset(out, 0, sizeof *out); return; }
    single_stats(c, s->item, s->material, s->quality, out);
    for (int p = 0; p < STACK_PARTS; p++) {
        if (s->parts[p].item >= c->item_count) continue;
        item_stats part;
        single_stats(c, s->parts[p].item, s->parts[p].material, s->parts[p].quality, &part);
        for (int i = 0; i < STAT_COUNT; i++) out->v[i] += part.v[i];
    }
    for (int p = 0; p < STACK_PARTS; p++) {
        if (s->parts[p].item >= c->item_count) continue;
        const item_stats *const mul = &c->items[s->parts[p].item].scale;
        for (int i = 0; i < STAT_COUNT; i++) out->v[i] *= mul->v[i];
    }
    float *const durability = &out->v[STAT_durability];
    if (c->items[s->item].spoil_hours > 0) *durability = FRESH;
    else if (*durability > 0) *durability = clampf(floorf(*durability), 1, 65535);
}

static int max_durability(const content *c, const item_stack *s) {
    item_stats st;
    stack_stats(c, s, &st);
    return (int)st.v[STAT_durability];
}

item_stack stack_make(const content *c, int item, int count, int quality) {
    item_stack s = EMPTY_STACK;
    if (item < 0 || item >= c->item_count || count <= 0) return s;
    s.item = (u16)item;
    s.count = (u16)mini(count, 65535);
    s.quality = (u8)clampi(quality, 0, 100);
    s.material = c->items[item].material;
    s.durability = (u16)max_durability(c, &s);
    return s;
}

/* --- merging --- */

int stack_same(const item_stack *a, const item_stack *b) {
    if (a->item != b->item || a->durability != b->durability || a->charge != b->charge || a->quality != b->quality ||
        a->material != b->material || a->flags != b->flags) return 0;
    for (int i = 0; i < STACK_PARTS; i++) {
        if (a->parts[i].item != b->parts[i].item) return 0;
        if (a->parts[i].item != NONE16 && (a->parts[i].material != b->parts[i].material || a->parts[i].quality != b->parts[i].quality)) return 0;
    }
    return 1;
}

static int stack_limit(const content *c, const item_stack *s) { return s->item < c->item_count ? maxi(c->items[s->item].stack_max, 1) : 1; }

/* Raw goods pour together whatever their quality and freshness are. Everything else has to be the same. */
static int pours(const item_def *d) { return d->kind == ITEM_MATERIAL || d->kind == ITEM_CONSUMABLE || d->kind == ITEM_AMMO; }

static int can_merge(const content *c, const item_stack *a, const item_stack *b) {
    if (stack_empty(a) || stack_empty(b) || a->item != b->item || a->item >= c->item_count) return 0;
    if (!pours(&c->items[a->item])) return stack_same(a, b);
    item_stack t = *b;
    t.quality = a->quality;
    t.durability = a->durability;
    return stack_same(a, &t);
}

static int merge_into(const content *c, item_stack *to, item_stack *from, int limit) {
    const int n = mini(mini(limit, from->count), stack_limit(c, to) - to->count);
    if (n <= 0) return 0;
    const u32 total = (u32)(to->count + n);
    to->durability = (u16)(((u32)to->durability * to->count + (u32)from->durability * (u32)n) / total);
    to->quality = (u8)(((u32)to->quality * to->count + (u32)from->quality * (u32)n + total / 2) / total);
    to->count = (u16)(to->count + n);
    from->count = (u16)(from->count - n);
    if (!from->count) *from = EMPTY_STACK;
    return n;
}

int slots_add(const content *c, item_stack *slots, int n, item_stack *in) {
    if (stack_empty(in)) return 0;
    for (int i = 0; i < n && in->count; i++)
        if (can_merge(c, &slots[i], in)) merge_into(c, &slots[i], in, in->count);
    for (int i = 0; i < n && !stack_empty(in); i++) {
        if (!stack_empty(&slots[i])) continue;
        const int k = mini(in->count, stack_limit(c, in));
        slots[i] = *in;
        slots[i].count = (u16)k;
        in->count = (u16)(in->count - k);
    }
    if (!in->count) *in = EMPTY_STACK;
    return in->count;
}

int slots_count(const item_stack *slots, int n, int item) {
    int total = 0;
    for (int i = 0; i < n; i++)
        if (!stack_empty(&slots[i]) && slots[i].item == item) total += slots[i].count;
    return total;
}

int slots_take(item_stack *slots, int n, int item, int count) {
    int taken = 0;
    for (int i = n - 1; i >= 0 && taken < count; i--) {
        if (stack_empty(&slots[i]) || slots[i].item != item) continue;
        const int k = mini(slots[i].count, count - taken);
        slots[i].count = (u16)(slots[i].count - k);
        if (!slots[i].count) slots[i] = EMPTY_STACK;
        taken += k;
    }
    return taken;
}

/* --- slots --- */

/* Only this player's own bag and clothes, and the one container this player has open: the slot numbers of a command
 * can never name anything else. */
item_stack *slot_ptr(sim *s, u32 who, u32 slot) {
    player *const p = &s->players[who];
    if (slot < BAG_SLOTS) return &p->bag[slot];
    if (slot >= 100 && slot < 100 + WEAR_COUNT) return &p->worn[slot - 100];
    if (slot >= 200 && p->open_container < MAX_CONTAINERS) {
        container *const crate = &s->containers[p->open_container];
        if (crate->used && slot - 200 < crate->slots && slot - 200 < CONTAINER_SLOTS) return &crate->slot[slot - 200];
    }
    return 0;
}

int container_open(const sim *s, u32 index) {
    for (int i = 0; i < s->player_top; i++)
        if (s->players[i].used && s->players[i].open_container == index) return 1;
    return 0;
}

void container_closed(sim *s, u32 index) {
    for (int i = 0; i < s->player_top; i++)
        if (s->players[i].open_container == index) s->players[i].open_container = NONE32;
}

static int is_worn_slot(u32 slot) { return slot >= 100 && slot < 100 + WEAR_COUNT; }

static int slot_accepts(const content *c, u32 slot, const item_stack *st) {
    if (stack_empty(st) || !is_worn_slot(slot)) return 1;
    const item_def *const d = &c->items[st->item];
    return st->count == 1 && d->kind == ITEM_WEARABLE && d->wear == slot - 100;
}

int player_give(sim *s, u32 who, item_stack st) {
    if (stack_empty(&st) || who >= MAX_PLAYERS) return 0;
    player *const p = &s->players[who];
    const int before = st.count, item = st.item;
    slots_add(s->c, p->bag, BAG_SLOTS, &st);
    const int kept = before - st.count;
    if (kept) sim_emit_to(s, who, EV_PICKUP, p->body.pos, (u32)item, (u16)item, (float)kept);
    if (kept && p->swing <= 0) player_do(s, who, DOING_PICKUP, 0, doing_seconds[DOING_PICKUP]);     /* what an axe brings in nobody bends down for */
    if (st.count) drop_spawn(s, st, v3_add(p->body.pos, v3(0, 0.5f, 0)), v3(0, 0, 0));
    return kept;
}

static void move_stack(sim *s, u32 who, u32 a, u32 b, u32 n) {
    const content *const c = s->c;
    item_stack *const from = slot_ptr(s, who, a), *const to = slot_ptr(s, who, b);
    if (!from || !to || from == to || stack_empty(from)) return;
    int count = n && n < from->count ? (int)n : from->count;
    if (is_worn_slot(b)) count = 1;
    item_stack part = *from;
    part.count = (u16)count;
    if (!slot_accepts(c, b, &part)) { sim_message(s, who, "That does not go there"); return; }
    if (stack_empty(to)) {
        *to = part;
        from->count = (u16)(from->count - count);
        if (!from->count) *from = EMPTY_STACK;
    } else if (!is_worn_slot(b) && can_merge(c, to, from)) {
        merge_into(c, to, from, count);
    } else {
        if (count != from->count || !slot_accepts(c, a, to)) return;
        const item_stack t = *to;
        *to = *from;
        *from = t;
    }
    if (is_worn_slot(b)) sim_emit_by(s, who, EV_EQUIP, s->players[who].body.pos, b - 100, to->item, 1);
}

static void quick_move(sim *s, u32 who, u32 slot) {
    item_stack *const st = slot_ptr(s, who, slot);
    if (!st || stack_empty(st)) return;
    player *const p = &s->players[who];
    if (slot >= 100) { slots_add(s->c, p->bag, BAG_SLOTS, st); return; }
    if (slot_ptr(s, who, 200)) {
        container *const crate = &s->containers[p->open_container];
        slots_add(s->c, crate->slot, crate->slots, st);
        return;
    }
    const item_def *const d = &s->c->items[st->item];
    if (d->kind == ITEM_WEARABLE && d->wear < WEAR_COUNT) { move_stack(s, who, slot, 100u + d->wear, 1); return; }
    if (slot < HOTBAR) slots_add(s->c, p->bag + HOTBAR, BAG_SLOTS - HOTBAR, st);
    else slots_add(s->c, p->bag, HOTBAR, st);
}

static int sorts_before(const content *c, const item_stack *a, const item_stack *b) {
    if (stack_empty(a) || stack_empty(b)) return !stack_empty(a) && stack_empty(b);
    const int ka = c->items[a->item].kind, kb = c->items[b->item].kind;
    if (ka != kb) return ka < kb;
    if (a->item != b->item) return a->item < b->item;
    if (a->material != b->material) return a->material < b->material;
    if (a->quality != b->quality) return a->quality > b->quality;
    return a->count > b->count;
}

static void sort_bag(sim *s, u32 who) {
    item_stack *const bag = s->players[who].bag + HOTBAR, old[BAG_SLOTS - HOTBAR];
    const int n = BAG_SLOTS - HOTBAR;
    memcpy(old, bag, sizeof old);
    for (int i = 0; i < n; i++) bag[i] = EMPTY_STACK;
    for (int i = 0; i < n; i++)
        if (slots_add(s->c, bag, n, &old[i])) player_give(s, who, old[i]);
    for (int i = 1; i < n; i++) {
        const item_stack x = bag[i];
        int j = i;
        for (; j > 0 && sorts_before(s->c, &x, &bag[j - 1]); j--) bag[j] = bag[j - 1];
        bag[j] = x;
    }
}

/* --- parts, repair, salvage --- */

/* Hands back `rounds` taken out of a weapon. An energy weapon only returns its cell while that is full. */
static void unload(sim *s, u32 who, const item_def *d, int rounds, int size, int by_cell) {
    if (d->ammo != NONE16 && rounds > 0 && (!by_cell || rounds >= size)) player_give(s, who, stack_make(s->c, d->ammo, by_cell ? 1 : rounds, 50));
}

static int magazine_of(const item_stats *st) { return st->v[STAT_magazine] >= 1 ? (int)st->v[STAT_magazine] : st->v[STAT_energy_use] > 0 ? 100 : 0; }

/* Rounds that no longer fit after losing a magazine go back to the bag. */
static void trim_charge(sim *s, u32 who, item_stack *w) {
    item_stats st;
    stack_stats(s->c, w, &st);
    const int size = magazine_of(&st), extra = w->charge - size;
    if (extra <= 0) return;
    w->charge = (u16)size;
    if (st.v[STAT_energy_use] <= 0) unload(s, who, &s->c->items[w->item], extra, size, 0);
}

static int part_index(const content *c, const item_stack *w, int part) {
    for (int i = 0; i < STACK_PARTS; i++)
        if (w->parts[i].item < c->item_count && c->items[w->parts[i].item].part == part) return i;
    return -1;
}

/* The removed part shares the wear of the whole. */
static item_stack take_part(const content *c, item_stack *w, int index) {
    const int before = max_durability(c, w);
    const float ratio = before > 0 ? minf((float)w->durability / (float)before, 1) : 1;
    const part_ref r = w->parts[index];
    item_stack out = stack_make(c, r.item, 1, r.quality);
    out.material = r.material;
    out.durability = (u16)((float)max_durability(c, &out) * ratio);
    w->parts[index] = (part_ref){ NONE16, 0xff, 0 };
    w->durability = (u16)((float)max_durability(c, w) * ratio);
    return out;
}

static void attach_part(sim *s, u32 who, u32 a, u32 b) {
    const content *const c = s->c;
    item_stack *const w = slot_ptr(s, who, a), *const p = slot_ptr(s, who, b);
    if (!w || !p || w == p || stack_empty(w) || stack_empty(p)) return;
    const item_def *const wd = &c->items[w->item], *const pd = &c->items[p->item];
    if (w->count != 1 || pd->kind != ITEM_PART || pd->part >= PART_SLOT_COUNT || !wd->slots[pd->part]) { sim_message(s, who, "That part does not fit"); return; }
    item_stack old = EMPTY_STACK;
    int index = part_index(c, w, pd->part);
    if (index >= 0) old = take_part(c, w, index);
    else for (int i = STACK_PARTS - 1; i >= 0; i--) if (w->parts[i].item == NONE16) index = i;
    if (index < 0) { sim_message(s, who, "No room for another part"); return; }
    const int part_max = max_durability(c, p), before = max_durability(c, w);
    const float part_ratio = part_max > 0 ? minf((float)p->durability / (float)part_max, 1) : 1;
    w->parts[index] = (part_ref){ p->item, p->material, p->quality };
    const int after = max_durability(c, w);
    w->durability = (u16)clampf((float)w->durability + (float)(after - before) * (after > before ? part_ratio : 1), after > 0, (float)after);
    p->count--;
    if (!p->count) *p = EMPTY_STACK;
    trim_charge(s, who, w);
    sim_emit_by(s, who, EV_EQUIP, s->players[who].body.pos, a, w->parts[index].item, 1);
    player_give(s, who, old);
}

static void detach_part(sim *s, u32 who, u32 a, u32 index) {
    item_stack *const w = slot_ptr(s, who, a);
    if (!w || stack_empty(w) || w->count != 1 || index >= STACK_PARTS || w->parts[index].item >= s->c->item_count) return;
    const u8 part = s->c->items[w->parts[index].item].part;
    if (part < PART_SLOT_COUNT && s->c->items[w->item].slots[part] == 2) { sim_message(s, who, "It needs this part. Swap it for another one"); return; }
    const item_stack out = take_part(s->c, w, (int)index);
    trim_charge(s, who, w);
    player_give(s, who, out);
}

static int repairs_with(const content *c, const item_stack *broken, const item_stack *st) {
    if (stack_empty(st)) return 0;
    const item_def *const d = &c->items[st->item];
    if (broken->material != 0xff && d->kind == ITEM_MATERIAL && st->material == broken->material) return 1;
    return c->items[broken->item].salvage[0].count && st->item == c->items[broken->item].salvage[0].item;
}

static const char *repair_name(const content *c, const item_stack *broken) {
    const amount rest = c->items[broken->item].salvage[0];
    return rest.count && rest.item < c->item_count ? c->items[rest.item].name : broken->material < c->material_count ? c->materials[broken->material].name : "of its material";
}

static void repair(sim *s, u32 who, u32 slot) {
    const content *const c = s->c;
    player *const p = &s->players[who];
    item_stack *const st = slot_ptr(s, who, slot);
    if (!st || stack_empty(st) || st->count != 1 || c->items[st->item].spoil_hours > 0) return;
    const int max = max_durability(c, st);
    if (max <= 0 || st->durability >= max) { sim_message(s, who, "It is not damaged"); return; }
    if (st->quality < 5) { sim_message(s, who, "It is too worn out to repair"); return; }
    const float missing = 1 - (float)st->durability / (float)max;
    const int need = maxi(1, (int)ceilf(missing * REPAIR_UNITS));
    if (!p->cheats.craft_free) {                                  /* the bag first, then the chests around */
        const item_stack broken = *st;
        *st = EMPTY_STACK;                                        /* not with itself */
        stock_list near;
        stock_open(s, who, &near);
        int have = 0, left = need;
        for (int i = 0; i < BAG_SLOTS; i++) if (repairs_with(c, &broken, &p->bag[i])) have += p->bag[i].count;
        for (int i = 0; i < near.kinds; i++) if (repairs_with(c, &broken, &near.kind[i].like)) have += (int)near.kind[i].count;
        for (int i = 0; i < BAG_SLOTS && left && have >= need; i++) {
            item_stack *const m = &p->bag[i];
            if (!repairs_with(c, &broken, m)) continue;
            const int k = mini(left, m->count);
            m->count = (u16)(m->count - k);
            if (!m->count) *m = EMPTY_STACK;
            left -= k;
        }
        for (int i = 0; i < near.kinds && left && have >= need; i++) if (repairs_with(c, &broken, &near.kind[i].like)) left -= stock_take(s, &near, &near.kind[i].like, left);
        *st = broken;
        if (have < need) {
            if (have) sim_message(s, who, "Repairing needs %d %s, %d missing", need, repair_name(c, st), need - have);
            else sim_message(s, who, "Repairing needs %d %s", need, repair_name(c, st));
            return;
        }
    }
    /* Lower quality is what lowers the maximum for good. Skilled hands lose less. */
    const float loss = missing * (6 - 0.04f * p->skill[SKILL_CRAFTING]);
    st->quality = (u8)(st->quality - clampi((int)ceilf(loss), 1, st->quality));
    st->durability = (u16)max_durability(c, st);
    skill_gain(s, who, SKILL_CRAFTING, 0.3f);
    sim_emit_to(s, who, EV_CRAFTED, p->body.pos, NONE32, st->item, 0);
}

static void dismantle(sim *s, u32 who, u32 slot) {
    const content *const c = s->c;
    player *const p = &s->players[who];
    item_stack *const st = slot_ptr(s, who, slot);
    if (!st || stack_empty(st)) return;
    const item_def *const d = &c->items[st->item];
    int useful = d->insight && !p->studied[st->item];
    for (int i = 0; i < 4; i++) useful |= d->salvage[i].count && d->salvage[i].item < c->item_count;
    for (int i = 0; i < STACK_PARTS; i++) useful |= st->parts[i].item != NONE16;
    if (!useful) { sim_message(s, who, "Nothing to gain from taking this apart"); return; }

    item_stack one = *st;
    one.count = 1;
    st->count--;
    if (!st->count) *st = EMPTY_STACK;
    const int max = max_durability(c, &one);
    const float ratio = max > 0 ? minf((float)one.durability / (float)max, 1) : 1;
    item_stats full;
    stack_stats(c, &one, &full);
    unload(s, who, d, one.charge, magazine_of(&full), full.v[STAT_energy_use] > 0);
    for (int i = 0; i < STACK_PARTS; i++)
        if (one.parts[i].item < c->item_count) player_give(s, who, take_part(c, &one, i));
    for (int i = 0; i < 4; i++) {
        if (d->salvage[i].item >= c->item_count) continue;
        const int n = (int)((float)d->salvage[i].count * ratio + rng_f(&s->rng));
        if (n > 0) player_give(s, who, stack_make(c, d->salvage[i].item, n, 50));
    }
    if (d->insight && !p->studied[one.item]) {
        p->studied[one.item] = 1;
        p->insight += d->insight;
        sim_message(s, who, "Learned from %s: +%d insight", d->name, d->insight);
    }
    skill_gain(s, who, SKILL_CRAFTING, 0.2f);
}

/* --- drops --- */

/* from: person + 1 for what somebody threw down by hand. age: what it starts with */
static void spawn(sim *s, item_stack st, vec3 pos, vec3 vel, u32 from, float age) {
    if (stack_empty(&st)) return;
    /* Piles merge, so that a full table is rare */
    u16 close[64];
    const int close_n = near_drops(s, pos, 1.5f, close, COUNT(close));
    for (int k = 0; k < (close_n < 0 ? s->drop_top : close_n); k++) {
        drop *const d = &s->drops[close_n < 0 ? k : close[k]];
        if (!d->used || !can_merge(s->c, &d->stack, &st) || v3_dist(d->pos, pos) > 1.5f) continue;
        merge_into(s->c, &d->stack, &st, st.count);
        if (!(age > 0)) d->age = 0;              /* litter gets no hour by being added to, and takes none from a pile */
        if (stack_empty(&st)) return;
    }
    while (!stack_empty(&st)) {
        int slot = s->drop_free;
        while (slot < s->drop_top && s->drops[slot].used) slot++;
        s->drop_free = slot;
        if (slot >= MAX_DROPS) slot = -1;
        else s->drop_top = maxi(s->drop_top, slot + 1);
        if (slot < 0) {
            slot = 0;
            for (int i = 1; i < s->drop_top; i++)
                if (s->drops[i].age > s->drops[slot].age) slot = i;
        }
        drop *const d = &s->drops[slot];
        const int n = mini(st.count, stack_limit(s->c, &st));
        *d = (drop){ .used = 1, .stack = st, .from = (u16)from, .pos = pos, .vel = vel, .age = age };
        d->stack.count = (u16)n;
        /* A resting drop has no velocity at all, so give new ones a push */
        if (v3_dot(vel, vel) < 1e-4f) d->vel = v3(rng_range(&s->rng, -0.6f, 0.6f), 1, rng_range(&s->rng, -0.6f, 0.6f));
        near_drop(s, (u32)slot);
        st.count = (u16)(st.count - n);
    }
}

void drop_spawn(sim *s, item_stack st, vec3 pos, vec3 vel) { spawn(s, st, pos, vel, 0, 0); }

/* Thrown down by hand. Online nobody has more than DROPS_EACH lying about: the oldest of their own goes first, so that
 * emptying one's pockets pushes nobody else's things out of the world. And what is thrown onto a stranger's base
 * does not lie there for an hour. */
static void drop_by_hand(sim *s, u32 who, item_stack st, vec3 pos, vec3 vel) {
    const u32 me = person_of(s, who);
    if (!s->rules.online || me >= MAX_PEOPLE) { drop_spawn(s, st, pos, vel); return; }
    int mine = 0, oldest = -1;
    for (int i = 0; i < s->drop_top; i++) {
        if (!s->drops[i].used || s->drops[i].from != me + 1) continue;
        mine++;
        if (oldest < 0 || s->drops[i].age > s->drops[oldest].age) oldest = i;
    }
    if (mine >= DROPS_EACH) { s->drops[oldest] = (drop){ .stack = EMPTY_STACK }; s->drop_free = mini(s->drop_free, oldest); }
    const u32 base = base_at(s, pos), holder = base_holder(s, base);
    spawn(s, st, pos, vel, me + 1, holder < MAX_PEOPLE && !friends(s, me, holder) ? DROP_LIFE - LITTER_LIFE : 0);
}

static void drop_move(sim *s, drop *d) {
    d->vel.y -= DROP_GRAVITY * SIM_DT;
    d->vel = v3_mul(d->vel, 0.998f);
    const float speed = v3_len(d->vel), step = speed * SIM_DT;
    if (step < 1e-6f) return;
    const vec3 dir = v3_mul(d->vel, 1 / speed);
    ray_hit hit;
    if (phys_raycast(s->phys, d->pos, dir, step + 0.05f, BODY_SOLID, PHYS_NONE, &hit)) {
        d->pos = v3_mad(hit.pos, hit.normal, 0.05f);
        if (hit.normal.y > 0.5f) d->vel = v3(0, 0, 0);
        else d->vel = v3_mul(v3_mad(d->vel, hit.normal, -1.3f * v3_dot(d->vel, hit.normal)), 0.7f);
    } else {
        d->pos = v3_mad(d->pos, dir, step);
    }
    const float floor_y = terrain_height(s->ground, d->pos.x, d->pos.z) + 0.05f;
    if (d->pos.y < floor_y) { d->pos.y = floor_y; d->vel = v3(0, 0, 0); }
}

static void drops_tick(sim *s) {
    int moved = 0;
    for (int i = 0; i < s->drop_top; i++) {
        drop *const d = &s->drops[i];
        if (!d->used) continue;
        d->age += SIM_DT;
        if (d->age > DROP_LIFE || stack_empty(&d->stack)) { *d = (drop){ .stack = EMPTY_STACK }; s->drop_free = mini(s->drop_free, i); continue; }
        if (d->vel.x != 0 || d->vel.y != 0 || d->vel.z != 0) { drop_move(s, d); moved = 1; continue; }
        /* The floor below may have been removed */
        ray_hit hit;
        if ((s->tick + (u64)i) % 30 == 0 && !phys_raycast(s->phys, v3_add(d->pos, v3(0, 0.05f, 0)), v3(0, -1, 0), 0.3f, BODY_SOLID, PHYS_NONE, &hit)) d->vel.y = -0.1f;
    }
    if (moved) near_changed(s);
}

/* --- spoilage and weight --- */

/* bag_of: the player whose bag this is and who is told, NOBODY for everything else */
static void spoil(sim *s, item_stack *slots, int n, u32 bag_of) {
    const content *const c = s->c;
    const u64 k = s->tick / SPOIL_PERIOD;
    for (int i = 0; i < n; i++) {
        if (stack_empty(&slots[i])) continue;
        const item_def *const d = &c->items[slots[i].item];
        if (d->spoil_hours <= 0) continue;
        /* Whole units per period without keeping a remainder anywhere */
        const double rate = (double)FRESH * SPOIL_PERIOD * SIM_DT / (d->spoil_hours * (DAY_SECONDS / 24));
        const int loss = (int)(floor((double)(k + 1) * rate) - floor((double)k * rate));
        if (slots[i].durability > loss) { slots[i].durability = (u16)(slots[i].durability - loss); continue; }
        const amount rest = d->salvage[0];
        const int left = slots[i].count * rest.count;
        slots[i] = EMPTY_STACK;
        if (left && rest.item < c->item_count) {
            slots[i] = stack_make(c, rest.item, mini(left, maxi(c->items[rest.item].stack_max, 1)), 30);
        }
        if (bag_of < MAX_PLAYERS) sim_message(s, bag_of, "%s has spoiled", d->name);
    }
}

static int keeps_cold(const sim *s, const container *crate) {
    if (crate->kind != 0 || crate->owner >= MAX_PIECES || !s->pieces[crate->owner].used) return 0;
    const u16 dev = s->pieces[crate->owner].device;
    return dev < MAX_DEVICES && s->devices[dev].kind == DEVICE_COOLER && s->devices[dev].active && s->devices[dev].satisfied > 0.5f;
}

void items_tick(sim *s) {
    while (s->drop_top > 0 && !s->drops[s->drop_top - 1].used) s->drop_top--;
    drops_tick(s);
    if (s->tick % SPOIL_PERIOD == 0) {
        /* Food in the bag of somebody who is away keeps: the world does not go on in their pockets */
        for (u32 who = 0; who < (u32)s->player_top; who++)
            if (player_active(s, who)) spoil(s, s->players[who].bag, BAG_SLOTS, who);
        for (int i = 0; i < s->drop_top; i++)
            if (s->drops[i].used) spoil(s, &s->drops[i].stack, 1, NOBODY);
    }
    for (int i = (int)(s->tick % SPOIL_PERIOD); i < s->container_top; i += SPOIL_PERIOD) {
        container *const crate = &s->containers[i];
        if (!crate->used) continue;
        if (!keeps_cold(s, crate)) spoil(s, crate->slot, crate->slots, NOBODY);
    }
    /* What a dead player left goes once it is empty and shut, but not under the hand that shut it: each is looked at once
     * a second, and goes the second time it is found so (looted, set when it was made, is the first time's mark).
     * creatures.c clears its own */
    for (int i = (int)(s->tick % REMAINS_PERIOD); i < s->container_top; i += REMAINS_PERIOD) {
        container *const crate = &s->containers[i];
        if (!crate->used || crate->kind != 2 || crate->owner != NONE32) continue;
        int left = container_open(s, (u32)i);
        for (int k = 0; k < crate->slots; k++) left |= !stack_empty(&crate->slot[k]);
        if (left || crate->looted) { crate->looted = (u8)left; continue; }
        if (crate->body != PHYS_NONE) phys_remove(s->phys, crate->body);
        *crate = (container){ .body = PHYS_NONE };
        s->container_free = mini(s->container_free, i);
    }

    for (u32 who = 0; who < (u32)s->player_top; who++) {
        if (!player_active(s, who)) continue;
        player *const p = &s->players[who];
        float weight = 0, carry = 0;
        item_stats st;
        for (int i = 0; i < BAG_SLOTS + WEAR_COUNT; i++) {
            const item_stack *const it = i < BAG_SLOTS ? &p->bag[i] : &p->worn[i - BAG_SLOTS];
            if (stack_empty(it)) continue;
            stack_stats(s->c, it, &st);
            weight += st.v[STAT_weight] * (float)it->count * (i < BAG_SLOTS ? 1.0f : 0.5f); /* worn things carry easier */
            if (i >= BAG_SLOTS) carry += st.v[STAT_carry];
        }
        p->carry_weight = weight;
        p->carry_max = content_carry(s->c) + carry;
    }
}

void items_command(sim *s, u32 who, const sim_cmd *cmd) {
    player *const p = &s->players[who];
    switch (cmd->kind) {
    case CMD_MOVE_STACK: move_stack(s, who, cmd->a, cmd->b, cmd->n); break;
    case CMD_DROP_STACK: {
        item_stack *const st = slot_ptr(s, who, cmd->a);
        if (!st || stack_empty(st)) break;
        item_stack out = *st;
        if (cmd->n && cmd->n < st->count) out.count = (u16)cmd->n;
        st->count = (u16)(st->count - out.count);
        if (!st->count) *st = EMPTY_STACK;
        const vec3 dir = look_dir(p->yaw, p->pitch * 0.5f);
        drop_by_hand(s, who, out, v3_mad(v3_sub(player_eye(s, who), v3(0, 0.3f, 0)), dir, 0.3f), v3_add(v3_mul(dir, 3), v3(0, 1, 0)));
        break;
    }
    case CMD_USE_ITEM: {
        const item_stack *const st = slot_ptr(s, who, cmd->a);
        if (!st || stack_empty(st)) break;
        const u8 kind = s->c->items[st->item].kind;
        if (kind == ITEM_BLUEPRINT) research_learn(s, who, cmd->a);
        else if (kind == ITEM_WEARABLE && cmd->a < BAG_SLOTS) move_stack(s, who, cmd->a, 100u + s->c->items[st->item].wear, 1);
        else consume_item(s, who, cmd->a);
        break;
    }
    case CMD_SELECT_HOTBAR:
        if (cmd->a < HOTBAR && cmd->a != p->hotbar) {
            p->hotbar = (u8)cmd->a;
            p->reload = p->draw = 0;
            sim_emit_by(s, who, EV_EQUIP, p->body.pos, NONE32, p->bag[cmd->a].item, 0);
        }
        break;
    case CMD_QUICK_MOVE: quick_move(s, who, cmd->a); break;
    case CMD_SORT_BAG: sort_bag(s, who); break;
    case CMD_ATTACH_PART: attach_part(s, who, cmd->a, cmd->b); break;
    case CMD_DETACH_PART: detach_part(s, who, cmd->a, cmd->b); break;
    case CMD_REPAIR: repair(s, who, cmd->a); break;
    case CMD_DISMANTLE: dismantle(s, who, cmd->a); break;
    default: break;
    }
}
