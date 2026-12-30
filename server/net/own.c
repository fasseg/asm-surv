#include "net/own.h"
#include <stdlib.h>

/* --- remains: the few containers that are somebody's and not empty, found by what changed --- */

#define TOGETHER 6.0f               /* metres: what lies this close is one place */
typedef struct grave { u32 box; u16 person; vec3 pos; } grave;
enum { RAIDED = 64, RAID_LOOK = 6, RAID_FELT = 200, RAID_SLACK = SIM_HZ / 2 };   /* RAID_FELT: a little wider than the 150 m a raid is felt in: the client draws that line */
struct own_graves { u64 tick; u32 version; int count, cap, top; grave *at; int raids; struct { u32 base; u8 raid; u64 until; vec3 pos; u16 holder; } raid[RAIDED]; };

own_graves *own_graves_create(void) { own_graves *const g = calloc(1, sizeof *g); if (!g) die("out of memory"); g->tick = ~0ull; return g; }
void own_graves_destroy(own_graves *g) { if (g) free(g->at); free(g); }

static void grave_look(own_graves *g, const sim *s, u32 i) {
    const container *const k = &s->containers[i];
    int holds = 0, at = 0;
    if (k->used && k->kind == 2 && k->owner == NONE32 && k->player < MAX_PEOPLE) for (int q = 0; q < k->slots && !holds; q++) holds = !stack_empty(&k->slot[q]);
    while (at < g->count && g->at[at].box != i) at++;
    if (at < g->count) {
        if (holds && g->at[at].person == k->player && !memcmp(&g->at[at].pos, &k->pos, sizeof k->pos)) return;
        memmove(g->at + at, g->at + at + 1, sizeof *g->at * (size_t)(--g->count - at));
        g->version++;
    }
    if (!holds) return;
    if (g->count == g->cap && !(g->at = realloc(g->at, sizeof *g->at * (size_t)(g->cap = g->cap ? 2 * g->cap : 64)))) die("out of memory");
    g->at[g->count++] = (grave){ i, k->player, k->pos };       /* the newest last */
    g->version++;
}
/* The bases with a raid on, every tenth of a second. A raid's clock runs in seconds that are counted down: the tick it
 * ends at is kept as it was first worked out unless the clock was set anew, so that rounding is no news */
static void raids_look(own_graves *g, const sim *s) {
    typeof(g->raid[0]) was[RAIDED];
    const int before = g->raids;
    memcpy(was, g->raid, sizeof was[0] * (size_t)before);
    g->raids = 0;
    for (int i = 0; i < s->base_top && g->raids < RAIDED; i++) {
        const base_state *const b = &s->bases[i];
        if (!b->used || !b->raid) continue;
        u64 until = s->tick + (u64)lroundf(maxf(b->timer, 0) * SIM_HZ);
        for (int k = 0; k < before; k++) if (was[k].base == (u32)i && was[k].raid == b->raid && llabs((long long)(was[k].until - until)) <= RAID_SLACK) until = was[k].until;
        g->raid[g->raids++] = (typeof(g->raid[0])){ (u32)i, (u8)mini(b->raid, OWN_RAID_MAX), until, b->pos, b->holder };
    }
}
static void raids_of(const own_graves *g, const sim *s, u32 who, u32 me, own_raid *out) {
    const vec3 here = s->players[who].body.pos;
    const u16 band = me < MAX_PEOPLE ? s->people[me].crew : 0;
    out->count = 0;
    for (int i = 0; i < g->raids && out->count < OWN_RAIDS; i++) {
        const u32 whose = (u32)g->raid[i].holder - 1;                 /* nobody's: far above MAX_PEOPLE */
        const int ours = whose < MAX_PEOPLE && (whose == me || (band && s->people[whose].crew == band));
        if (!ours && hypotf(g->raid[i].pos.x - here.x, g->raid[i].pos.z - here.z) > RAID_FELT) continue;
        out->at[out->count].base = g->raid[i].base; out->at[out->count].raid = g->raid[i].raid; out->at[out->count].until = g->raid[i].until; out->at[out->count].pos = g->raid[i].pos;
        out->count++;
    }
}
static int same_raids(const own_raid *a, const own_raid *b) {
    if (a->count != b->count) return 0;
    for (u32 i = 0; i < a->count; i++)
        if (a->at[i].base != b->at[i].base || a->at[i].raid != b->at[i].raid || a->at[i].until != b->at[i].until || v3_dist(a->at[i].pos, b->at[i].pos) > 0.5f) return 0;
    return 1;
}
void own_graves_tick(own_graves *g, const sim *s) {
    const sim_stamps *const st = s->stamps;
    const int all = !st || s->tick != g->tick + 1, top = maxi(s->container_top, g->top);     /* a tick that was not looked at: everything again */
    g->tick = s->tick; g->top = s->container_top;
    if (s->tick % RAID_LOOK == 0 || all) raids_look(g, s);
    if (!all && !st->changed[STAMP_CONTAINER]) return;
    for (int i = s->layout->loot_count; i < top && i < MAX_CONTAINERS; i++) if (all || st->container[i] == s->tick) grave_look(g, s, (u32)i);
}
/* One's places, the last death first */
static void left_of(const own_graves *g, u32 whose, own_left *out) {
    out->count = 0;
    for (int i = g->count - 1; i >= 0 && out->count < OWN_PLACES; i--) {
        if (g->at[i].person != whose) continue;
        int near = 0;
        for (u32 k = 0; k < out->count && !near; k++) near = v3_dist(out->pos[k], g->at[i].pos) < TOGETHER;
        if (!near) out->pos[out->count++] = g->at[i].pos;
    }
}

#define SKILL_STEPS 16383
static u16 skill_step(float v) { return (u16)lroundf(clampf(v, 0, 100) * (SKILL_STEPS / 100.0f)); }
static int same_stack(const item_stack *a, const item_stack *b) {
    if (stack_empty(a) || stack_empty(b)) return stack_empty(a) == stack_empty(b);
    return a->item == b->item && a->count == b->count && a->durability == b->durability && a->charge == b->charge && a->quality == b->quality
        && a->material == b->material && a->flags == b->flags && !memcmp(a->parts, b->parts, sizeof a->parts);
}
static int same_stacks(const item_stack *a, const item_stack *b, int n) { for (int i = 0; i < n; i++) if (!same_stack(&a[i], &b[i])) return 0; return 1; }

u32 own_make(const sim *s, u32 who, const own_graves *graves, const own_seen *seen, own_seen *next, u8 *buf, u32 cap) {
    const player *const p = &s->players[who];
    const u32 tick = (u32)s->tick;
    u32 parts = 0, type = PM_OWN;
    *next = *seen;
    next->any = 1;

    own_bag bag = { 0 };
    for (int i = 0; i < OWN_SLOTS; i++) {
        const item_stack *const now = i < BAG_SLOTS ? &p->bag[i] : &p->worn[i - BAG_SLOTS];
        if (seen->any && same_stack(now, &seen->slot[i])) continue;
        bag.mask |= 1ull << i; bag.slot[i] = next->slot[i] = *now;
    }
    if (bag.mask) parts |= OWN_BAG;

    /* The queue as it is; while only its progress moves, ten times a second is enough for a bar */
    own_craft craft;
    int queue = !seen->any, moved = 0;
    for (int i = 0; i < QUEUE_LEN; i++) {
        craft.q[i].recipe = p->craft[i].recipe; craft.q[i].count = p->craft[i].count; craft.q[i].progress = p->craft[i].progress;
        memcpy(craft.q[i].inputs, p->craft[i].inputs, sizeof craft.q[i].inputs);
        const int there = craft.q[i].count != 0, was = seen->craft.q[i].count != 0;
        if (!there && !was) continue;
        if (there != was || craft.q[i].recipe != seen->craft.q[i].recipe || craft.q[i].count != seen->craft.q[i].count || !same_stacks(craft.q[i].inputs, seen->craft.q[i].inputs, 6)) queue = 1;
        else if (craft.q[i].progress != seen->craft.q[i].progress) moved = 1;
    }
    if (queue || (moved && tick - seen->craft_tick >= 6)) { parts |= OWN_CRAFT; next->craft = craft; next->craft_tick = tick; }

    own_know know;
    memcpy(know.known, p->known, sizeof know.known); memcpy(know.studied, p->studied, sizeof know.studied); know.insight = p->insight;
    if (!seen->any || memcmp(know.known, seen->know.known, sizeof know.known) || memcmp(know.studied, seen->know.studied, sizeof know.studied) || know.insight != seen->know.insight) { parts |= OWN_KNOW; next->know = know; }

    float skill[SKILL_COUNT];
    for (int i = 0; i < SKILL_COUNT; i++) {
        skill[i] = p->skill[i];
        if (!seen->any || skill_step(skill[i]) != seen->skill[i]) { parts |= OWN_SKILL; next->skill[i] = skill_step(skill[i]); }
    }

    own_misc misc = { .bed_piece = p->bed_piece, .open_container = p->open_container, .open_device = p->open_device, .caves_seen = p->caves_seen, .cheats = p->cheats, .stats = p->stats };
    misc.stats.distance = floorf(misc.stats.distance / 10) * 10;        /* walking alone is no news */
    const own_misc *const m0 = &seen->misc;
    if (!seen->any || misc.bed_piece != m0->bed_piece || misc.open_container != m0->open_container || misc.open_device != m0->open_device || misc.caves_seen != m0->caves_seen
        || misc.cheats.god != m0->cheats.god || misc.cheats.noclip != m0->cheats.noclip || misc.cheats.build_free != m0->cheats.build_free || misc.cheats.craft_free != m0->cheats.craft_free
        || misc.stats.kills != m0->stats.kills || misc.stats.crafted != m0->stats.crafted || misc.stats.built != m0->stats.built || misc.stats.harvested != m0->stats.harvested
        || misc.stats.deaths != m0->stats.deaths || misc.stats.raids_survived != m0->stats.raids_survived || misc.stats.distance != m0->stats.distance) { parts |= OWN_MISC; next->misc = misc; }

    /* What is looked into: the open container, or the open device's. Closed, there is nothing to tell (OWN_MISC said so) */
    const device *const dev = p->open_device < MAX_DEVICES && s->devices[p->open_device].used ? &s->devices[p->open_device] : 0;
    const u32 ci = p->open_container < MAX_CONTAINERS ? p->open_container : dev && dev->container < MAX_CONTAINERS ? dev->container : NONE32;
    own_box open = { 0 };
    next->box_open = 0;
    if (ci != NONE32 && s->containers[ci].used) {
        const container *const k = &s->containers[ci];
        const int fresh = !seen->box_open || seen->box.index != ci || seen->box.slots != k->slots;
        open.index = ci; open.slots = mini(k->slots, CONTAINER_SLOTS);
        for (u32 i = 0; i < open.slots; i++) {
            if (!fresh && same_stack(&k->slot[i], &seen->box.slot[i])) continue;
            open.mask |= 1u << i; open.slot[i] = k->slot[i];
        }
        next->box_open = 1;
        if (fresh || open.mask) {
            parts |= OWN_BOX;
            next->box.index = ci; next->box.slots = open.slots;
            for (u32 i = 0; i < open.slots; i++) if (open.mask >> i & 1) next->box.slot[i] = open.slot[i];
        }
    }

    own_panel panel = { 0 };
    next->panel_open = 0;
    if (dev) {
        panel.index = p->open_device;
        panel.stored = dev->stored; panel.water_stored = dev->water_stored; panel.temperature = dev->temperature; panel.fuel = dev->fuel;
        panel.satisfied = dev->satisfied; panel.progress = dev->progress; panel.timer = dev->timer;
        int differs = !seen->panel_open || seen->panel.index != panel.index, drifts = 0;
        for (int i = 0; i < QUEUE_LEN; i++) {
            panel.q[i].recipe = dev->queue[i].recipe; panel.q[i].count = dev->queue[i].count; panel.q[i].who = dev->queue[i].who;
            memcpy(panel.q[i].inputs, dev->queue[i].inputs, sizeof panel.q[i].inputs);
            const int there = panel.q[i].count != 0, was = seen->panel.q[i].count != 0;
            if (!there && !was) continue;
            if (there != was || panel.q[i].recipe != seen->panel.q[i].recipe || panel.q[i].count != seen->panel.q[i].count || panel.q[i].who != seen->panel.q[i].who
                || !same_stacks(panel.q[i].inputs, seen->panel.q[i].inputs, 6)) differs = 1;
        }
        const own_panel *const o = &seen->panel;
        if (panel.stored != o->stored || panel.water_stored != o->water_stored || panel.temperature != o->temperature || panel.fuel != o->fuel || panel.satisfied != o->satisfied
            || panel.progress != o->progress || panel.timer != o->timer) drifts = 1;
        next->panel_open = 1;
        if (differs || (drifts && tick - seen->panel_tick >= 6)) { parts |= OWN_PANEL; next->panel = panel; next->panel_tick = tick; }
    }
    /* Who one is among the people (people.c). Alone in a world of one's own there is nothing to tell */
    own_person self = { .person = NONE16 };
    const u32 me = person_of(s, who);
    if (me < MAX_PEOPLE && s->people[me].used) {
        const person *const q = &s->people[me];
        const crew *const c = q->crew && q->crew <= MAX_CREWS && s->crews[q->crew - 1].used ? &s->crews[q->crew - 1] : 0;
        self = (own_person){ .person = (u16)me, .crew = q->crew, .invite = q->invite, .grace_crew = q->grace_crew, .grace_person = q->grace_person, .rights = q->rights, .pieces = q->pieces, .devices = q->devices,
                             .joined = q->joined, .invited = q->invited, .grace_until = q->grace_until, .unstuck = q->unstuck, .unstuck_at = p->unstuck_at, .fight_until = p->fight_until,
                             .founder_seen = c && c->founder < MAX_PEOPLE ? s->people[c->founder].seen : 0 };
    }
    const own_person *const o = &seen->person;
    if (!seen->any || self.person != o->person || self.crew != o->crew || self.invite != o->invite || self.grace_crew != o->grace_crew || self.grace_person != o->grace_person || self.rights != o->rights
        || self.pieces != o->pieces || self.devices != o->devices || self.joined != o->joined || self.invited != o->invited || self.grace_until != o->grace_until || self.unstuck != o->unstuck
        || self.unstuck_at != o->unstuck_at || self.fight_until != o->fight_until || self.founder_seen != o->founder_seen) { parts |= OWN_PERSON; next->person = self; }
    own_show show = { .look = p->look, .doing = p->doing, .hits = p->hits, .hit_from = p->hit_from, .harm = p->life.dead ? p->harm : 0, .harm_what = p->life.dead && p->harm ? p->harm_what : 0 };
    if (p->doing) {
        show.doing_arg = p->doing_arg; show.since = p->doing_since; show.until = p->doing_until;
        if (player_rests(p)) { show.yaw = p->seat_yaw; show.stood = p->stood; }
    }
    const own_show *const w = &seen->show;
    if (!seen->any || show.look != w->look || show.doing != w->doing || show.doing_arg != w->doing_arg || show.hits != w->hits || show.hit_from != w->hit_from
        || show.since != w->since || show.until != w->until || show.yaw != w->yaw || show.harm != w->harm || show.harm_what != w->harm_what) { parts |= OWN_SHOW; next->show = show; }
    /* Where one's remains lie: looked up again only when any remains anywhere changed */
    own_left left = { 0 };
    if (graves && (!seen->any || seen->left_version != graves->version)) {
        left_of(graves, me, &left);
        next->left_version = graves->version;
        if (!seen->any || left.count != seen->left.count || memcmp(left.pos, seen->left.pos, sizeof left.pos[0] * left.count)) { parts |= OWN_LEFT; next->left = left; }
    }
    /* The raids that are one's business: a handful of bases at most are looked at */
    own_raid raid = { 0 };
    if (graves && (graves->raids || seen->raid.count || !seen->any)) {
        raids_of(graves, s, who, me, &raid);
        if (!seen->any ? raid.count != 0 : !same_raids(&raid, &seen->raid)) { parts |= OWN_RAID; next->raid = raid; }
    }
    /* The pipes of the device one looks at. The sums walk every device: twice a second while one keeps looking */
    own_pipes pipes = { .dev = NONE32 };
    {
        const u32 at = p->target.kind == BODY_PIECE && p->target.index < (u32)s->piece_top && s->pieces[p->target.index].used ? s->pieces[p->target.index].device : NONE16;
        if (at < MAX_DEVICES && s->devices[at].used && s->devices[at].water_net != NONE16) {
            if (seen->any && seen->pipes.dev == at && tick - seen->pipes_tick < SIM_HZ / 2) pipes = seen->pipes;
            else {
                next->pipes_tick = tick;
                const net_info n = network_info(s, at, LINK_WATER);
                pipes = (own_pipes){ at, (u32)clampf(n.made * 10 + 0.5f, 0, 1e6f), (u32)clampf(n.used * 10 + 0.5f, 0, 1e6f), (u32)clampf(n.stored, 0, 1e6f), (u32)clampf(n.capacity, 0, 1e6f), device_water_dirty(s, at) != 0 };
            }
        }
        if (!seen->any ? pipes.dev != NONE32 : memcmp(&pipes, &seen->pipes, sizeof pipes) != 0) parts |= OWN_PIPES;
        next->pipes = pipes;
    }
    if (!parts) return 0;

    bitio b = bits_writer(buf, cap);
    bits_uint(&b, &type, 0, 255);
    bits_uint(&b, &parts, 1, OWN_ALL);
    if (parts & OWN_BAG) proto_own_bag_x(&b, &bag, 0);
    if (parts & OWN_CRAFT) proto_own_craft_x(&b, &craft, s->c);
    if (parts & OWN_KNOW) proto_own_know_x(&b, &know, s->c);
    if (parts & OWN_SKILL) proto_own_skill_x(&b, skill);
    if (parts & OWN_MISC) proto_own_misc_x(&b, &misc);
    if (parts & OWN_BOX) proto_own_box_x(&b, &open, 0);
    if (parts & OWN_PANEL) proto_own_panel_x(&b, &panel, s->c);
    if (parts & OWN_PERSON) proto_own_person_x(&b, &self);
    if (parts & OWN_SHOW) proto_own_show_x(&b, &show);
    if (parts & OWN_LEFT) proto_own_left_x(&b, &left);
    if (parts & OWN_RAID) proto_own_raid_x(&b, &raid);
    if (parts & OWN_PIPES) proto_own_pipes_x(&b, &pipes);
    return b.bad ? 0 : (u32)bits_size(&b);
}

/* What a slot takes on the wire at most, in bits (proto_stack_x), and a chest beside its slots */
static u32 stack_bits(const item_stack *st) { u32 n = 112; for (int i = 0; i < STACK_PARTS; i++) if (st->parts[i].item != NONE16) n += 26; return stack_empty(st) ? 1 : n; }
enum { CHEST_BITS = 56 };
u32 own_stock_make(const sim *s, u32 who, const stock_told *seen, stock_told *next, u8 *buf, u32 cap, int *more) {
    static own_stock m;
    static const item_stack nothing = EMPTY_STACK;
    u16 near[STOCK_CHESTS];
    const int count = stock_chests(s, who, s->players[who].body.pos, near);
    int news = count != seen->count;             /* in which order they come is no news: the client knows where it stands */
    u32 type = PM_OWN, parts = OWN_STOCK, bits = 64 + (u32)count * CHEST_BITS;
    m.count = 0;
    *more = 0;
    for (int i = 0; i < count; i++) {
        const container *const k = &s->containers[near[i]];
        int was = 0;
        while (was < seen->count && seen->box[was] != near[i]) was++;
        const int known = was < seen->count;
        int slots = mini(k->slots, CONTAINER_SLOTS);
        u32 mask = 0, cost = 0;
        for (int q = 0; q < slots; q++) {
            if (same_stack(&k->slot[q], known ? &seen->slot[was][q] : &nothing)) continue;
            mask |= 1u << q; cost += stack_bits(&k->slot[q]);
        }
        if (bits + cost > cap * 8) {             /* the next message has room: until then it is as it was, or not there */
            *more = 1;
            if (!known) continue;
            mask = 0; cost = 0; slots = seen->slots[was];
        }
        bits += cost;
        news |= mask || !known || slots != seen->slots[was];
        const u32 at = m.count++;
        m.at[at].box = near[i]; m.at[at].slots = (u8)slots; m.at[at].mask = mask;
        for (int q = 0; q < slots; q++) if (mask >> q & 1) m.slot[at][q] = k->slot[q];
    }
    if (!news) return 0;
    *next = *seen;
    proto_stock_apply(next, &m);
    bitio b = bits_writer(buf, cap);
    bits_uint(&b, &type, 0, 255);
    bits_uint(&b, &parts, 1, OWN_ALL);
    proto_own_stock_x(&b, &m, s->c);
    return b.bad ? 0 : (u32)bits_size(&b);
}
