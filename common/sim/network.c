/* Devices and what flows between them: power, water, items, heat.
 *
 * Time: one game hour is 60 real seconds, so a battery of 100 Wh feeds a 100 W lamp for one real minute. Water rates are
 * litres per real minute, which is the same as litres per game hour. While a lone player sleeps both run SLEEP_RATE faster (sim_rate).
 *
 * Water: pumps and rain collectors give dirty water, and one of them makes its whole network dirty. A purifier separates two
 * networks: links that end at it bring raw water, links that start at it carry clean water. Water devices keep 1 in
 * `filter` while what they hold is dirty.
 *
 * A collector or purifier with slots fills bottles from its water.
 *
 * `timer` holds how open a solar panel, wind turbine, rain collector or farm plot is to the sky and whether a pump
 * reaches water (0..1, below 0 = not measured yet). For a farm plot `aim_yaw` is the lamp light it gets. */
#include "sim/sim.h"
#include <stdio.h>

enum { STEP = 6, SLOW = 32 };      /* ticks per network step, steps between two looks at the surroundings */
#define LINK_RANGE 25.0f
#define GAME_HOUR 60.0f            /* real seconds */
#define BATTERY_RATE 2.0f          /* a battery empties or fills in half a game hour at most */
#define REACTOR_FUEL 3600.0f       /* fuel that burns longer than this is for reactors only */
#define PLOT_SECONDS DAY_SECONDS   /* growth under ideal conditions */
#define PLOT_YIELD 5
#define BOTTLE 0.5f                /* litres in one item of water */

/* Derived from links, rebuilt when network_dirty or when another simulation was here last. */
static struct {
    u32 key;
    int first_out[MAX_DEVICES + 1], first_in[MAX_DEVICES + 1];   /* item links by device */
    u16 out[MAX_LINKS], in[MAX_LINKS];
    u16 raw_net[MAX_DEVICES];                                    /* purifier: the network it draws from */
    int dirty_item, clean_item;                                  /* bottled water, -1 = the content has none */
} N;

static const piece_def *def_of(const sim *s, const device *d) { return &s->c->pieces[s->pieces[d->piece].def]; }
static int is_on(const sim *s, const device *d) { return s->pieces[d->piece].on; }
static int used(const sim *s, u32 i) { return i < (u32)s->device_top && s->devices[i].used; }
static int is_mover(const device *d) { return d->kind == DEVICE_CONVEYOR || d->kind == DEVICE_SORTER; }
static int is_tank(const device *d) { return d->kind == DEVICE_TANK || d->kind == DEVICE_RAIN_COLLECTOR || d->kind == DEVICE_PURIFIER; }
static int is_raw(const device *d) { return d->kind == DEVICE_PUMP || d->kind == DEVICE_RAIN_COLLECTOR; }

u32 sim_key(sim *s) {
    static u32 last;
    if (!s->derived_key) s->derived_key = ++last;
    return s->derived_key;
}

static float water_capacity(const device *d, const piece_def *p) {
    if (d->kind == DEVICE_PUMP) return 0;
    if (p->water_store > 0) return p->water_store;
    return is_tank(d) ? 20 : d->kind == DEVICE_FARM_PLOT || p->water < 0 ? maxf(5, fabsf(p->water)) : 0;
}
static int drinks(const device *d, const piece_def *p) { return !is_tank(d) && d->kind != DEVICE_PUMP && (d->kind == DEVICE_FARM_PLOT || p->water < 0); }

static int takes_link(const device *d, const piece_def *p, int kind) {
    switch (kind) {
    case LINK_POWER: return p->power != 0 || d->kind == DEVICE_BATTERY || d->kind == DEVICE_SWITCH || d->kind == DEVICE_STATION;
    case LINK_WATER: return d->kind == DEVICE_PUMP || water_capacity(d, p) > 0;
    case LINK_ITEM: return is_mover(d) || d->container != NONE16;
    default: return 0;
    }
}

/* --- networks --- */

static u16 root(u16 *up, u16 i) {
    while (up[i] != i) { up[i] = up[up[i]]; i = up[i]; }
    return i;
}
static void join(u16 *up, u16 a, u16 b) {
    a = root(up, a); b = root(up, b);
    if (a < b) up[b] = a; else up[a] = b;
}

/* A network is named after its lowest device. */
static void rebuild(sim *s) {
    static u16 power[MAX_DEVICES], water[MAX_DEVICES];
    for (int i = 0; i < s->device_top; i++) { power[i] = water[i] = (u16)i; N.raw_net[i] = NONE16; }
    memset(N.first_out, 0, sizeof N.first_out);
    memset(N.first_in, 0, sizeof N.first_in);
    for (int i = 0; i < s->link_top; i++) {
        link *l = &s->links[i];
        if (!l->used) continue;
        if (!used(s, l->a) || !used(s, l->b)) { l->used = 0; continue; }
        const device *a = &s->devices[l->a], *b = &s->devices[l->b];
        if (l->kind == LINK_POWER) {
            if ((a->kind != DEVICE_SWITCH || is_on(s, a)) && (b->kind != DEVICE_SWITCH || is_on(s, b))) join(power, l->a, l->b);
        } else if (l->kind == LINK_WATER) {
            if (b->kind != DEVICE_PURIFIER) join(water, l->a, l->b);
        } else { N.first_out[l->a + 1]++; N.first_in[l->b + 1]++; }
    }
    while (s->link_top && !s->links[s->link_top - 1].used) s->link_top--;
    for (int i = 0; i < MAX_DEVICES; i++) { N.first_out[i + 1] += N.first_out[i]; N.first_in[i + 1] += N.first_in[i]; }
    static int po[MAX_DEVICES], pi[MAX_DEVICES];
    memcpy(po, N.first_out, sizeof po);
    memcpy(pi, N.first_in, sizeof pi);
    for (int i = 0; i < s->link_top; i++) {
        const link *l = &s->links[i];
        if (!l->used) continue;
        if (l->kind == LINK_ITEM) { N.out[po[l->a]++] = l->b; N.in[pi[l->b]++] = l->a; }
        else if (l->kind == LINK_WATER && s->devices[l->b].kind == DEVICE_PURIFIER && N.raw_net[l->b] == NONE16) N.raw_net[l->b] = root(water, l->a);
    }
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        if (!d->used) continue;
        const piece_def *p = def_of(s, d);
        d->power_net = takes_link(d, p, LINK_POWER) ? root(power, (u16)i) : NONE16;
        d->water_net = takes_link(d, p, LINK_WATER) ? root(water, (u16)i) : NONE16;
    }
    N.dirty_item = content_find_item(s->c, "dirty_water");
    N.clean_item = content_find_item(s->c, "clean_water");
    N.key = sim_key(s);
    s->network_dirty = 0;
}

/* --- fuel --- */

static int burns_fuel(const device *d, const piece_def *p) {
    if (d->container == NONE16) return 0;
    if (d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) return 1;
    return p->power >= 0 && ((d->kind == DEVICE_STATION && p->max_temperature > 0) || d->kind == DEVICE_LIGHT || d->kind == DEVICE_HEATER);
}
static int is_fuel(const sim *s, const device *d, u16 item) {
    const float f = s->c->items[item].fuel;
    return f > 0 && (f >= REACTOR_FUEL) == (d->kind == DEVICE_REACTOR);
}
static int makes(const sim *s, const device *d, u16 item) {
    if (d->kind != DEVICE_STATION) return 0;
    for (int i = 0; i < s->c->recipe_count; i++) {
        const recipe_def *r = &s->c->recipes[i];
        for (int k = 0; k < r->output_count; k++) if (r->outputs[k].item == item && r->station == def_of(s, d)->station) return 1;
    }
    return 0;
}
/* The poorest fuel goes first, and what the station makes itself last: a kiln keeps its charcoal, a campfire its rubber. */
static item_stack *find_fuel(sim *s, const device *d) {
    container *c = &s->containers[d->container];
    item_stack *best = 0;
    float least = 0;
    for (int i = 0; i < c->slots; i++) {
        if (stack_empty(&c->slot[i]) || !is_fuel(s, d, c->slot[i].item)) continue;
        const float value = s->c->items[c->slot[i].item].fuel + (makes(s, d, c->slot[i].item) ? REACTOR_FUEL : 0);
        if (!best || value < least) { best = &c->slot[i]; least = value; }
    }
    return best;
}
static int can_burn(sim *s, const device *d, const piece_def *p) { return !burns_fuel(d, p) || d->fuel > 0 || find_fuel(s, d); }
static int burn(sim *s, device *d, const piece_def *p, float seconds) {
    if (!burns_fuel(d, p)) return 1;
    while (d->fuel < seconds) {
        item_stack *f = find_fuel(s, d);
        if (!f) break;
        d->fuel += s->c->items[f->item].fuel;
        if (!--f->count) *f = EMPTY_STACK;
    }
    const int lit = d->fuel > 0;
    d->fuel = maxf(0, d->fuel - seconds);
    return lit;
}

/* --- power --- */

static const room *room_of(const sim *s, const device *d) { return room_at(s, v3_add(s->pieces[d->piece].pos, v3(0, 0.1f, 0))); }
static float air_at(const sim *s, const device *d) {
    const room *r = room_of(s, d);
    const vec3 p = s->pieces[d->piece].pos;
    return r ? r->temperature : air_temperature(&s->weather, terrain_biome(s->ground, p.x, p.z), s->time, p.y);
}

/* Heaters and coolers rest once their room is comfortable. */
static int wants_climate(const sim *s, const device *d) {
    if (d->kind == DEVICE_COOLER && d->container != NONE16) return 1;       /* a fridge */
    const room *r = room_of(s, d);
    if (!r) return 1;
    return d->kind == DEVICE_HEATER ? r->temperature < (d->active ? 22 : 20) : r->temperature > (d->active ? 20 : 23);
}

static float demand_of(const sim *s, const device *d, const piece_def *p) {
    float draw = p->power < 0 ? -p->power : 0;
    if (!is_on(s, d)) return 0;
    switch (d->kind) {
    case DEVICE_STATION:
        if (p->station == STATION_RESEARCH) {       /* only while someone uses it */
            for (int i = 0; i < s->player_top; i++) if (s->players[i].used && s->players[i].online && s->players[i].open_device == (u32)(d - s->devices)) return draw;
            return 0;
        }
        if (!d->queue[0].count) return 0;
        if (d->queue[0].recipe < s->c->recipe_count) draw += s->c->recipes[d->queue[0].recipe].power;
        return draw;
    case DEVICE_HEATER: case DEVICE_COOLER: return draw > 0 && wants_climate(s, d) ? draw : 0;
    case DEVICE_PUMP: return d->timer > 0 ? draw : 0;
    case DEVICE_PURIFIER: {
        const int bottles = d->container != NONE16 && N.dirty_item >= 0 && slots_count(s->containers[d->container].slot, s->containers[d->container].slots, N.dirty_item) > 0;
        return (bottles || N.raw_net[d - s->devices] != NONE16) && d->water_stored < water_capacity(d, p) * 0.98f ? draw : 0;
    }
    default: return draw;
    }
}

static float renewable(const sim *s, const device *d, const piece_def *p) {
    const weather *w = &s->weather;
    if (p->power <= 0 || !is_on(s, d)) return 0;
    if (d->kind == DEVICE_SOLAR) return p->power * d->timer * sqrtf(maxf(0, sun_height(s->time))) * (1 - 0.75f * w->cloud) * (1 - 0.85f * w->dust);
    if (d->kind == DEVICE_WIND) return p->power * d->timer * clampf((w->wind - 1.5f) / 10.5f, 0, 1);
    return 0;
}

typedef struct power_sum { float free, fuel, demand, out, in, share, charge, discharge, throttle, use_free; } power_sum;

/* Sun and wind first, then burners, then batteries. What nobody needs is not made, so made = used + charged - discharged. */
static void power_step(sim *s, float dt) {
    static power_sum sum[MAX_DEVICES];
    static float amount_of[MAX_DEVICES];
    const float hours = dt / GAME_HOUR;
    memset(sum, 0, sizeof sum[0] * (size_t)s->device_top);
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        amount_of[i] = 0;
        if (!d->used || d->power_net == NONE16) continue;
        const piece_def *p = def_of(s, d);
        power_sum *n = &sum[d->power_net];
        if (d->kind == DEVICE_SOLAR || d->kind == DEVICE_WIND) n->free += amount_of[i] = renewable(s, d, p);
        else if (d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) { if (is_on(s, d) && can_burn(s, d, p)) n->fuel += amount_of[i] = maxf(0, p->power); }
        else if (d->kind == DEVICE_BATTERY) {
            n->out += minf(d->stored / hours, p->power_store * BATTERY_RATE);
            n->in += minf(maxf(0, p->power_store - d->stored) / hours, p->power_store * BATTERY_RATE);
        } else n->demand += amount_of[i] = demand_of(s, d, p);
    }
    for (int i = 0; i < s->device_top; i++) {
        power_sum *n = &sum[i];
        const float want = n->demand + n->in;
        n->use_free = n->free > 0 ? minf(1, want / n->free) : 0;
        n->throttle = n->fuel > 0 ? clampf((want - n->free) / n->fuel, 0, 1) : 0;
        const float made = n->free * n->use_free + n->fuel * n->throttle;
        if (made >= n->demand) { n->share = 1; n->charge = n->in > 0 ? minf(1, (made - n->demand) / n->in) : 0; }
        else {
            const float missing = n->demand - made;
            n->discharge = n->out > 0 ? minf(1, missing / n->out) : 0;
            n->share = minf(1, (made + n->out * n->discharge) / n->demand);
        }
    }
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        if (!d->used || d->power_net == NONE16) continue;
        const piece_def *p = def_of(s, d);
        const power_sum *n = &sum[d->power_net];
        switch (d->kind) {
        case DEVICE_SOLAR: case DEVICE_WIND:
            d->satisfied = p->power > 0 ? amount_of[i] * n->use_free / p->power : 0;
            d->active = amount_of[i] > 0;
            break;
        case DEVICE_GENERATOR: case DEVICE_REACTOR:
            d->satisfied = amount_of[i] > 0 ? n->throttle : 0;
            d->active = d->satisfied > 0;
            d->starved = is_on(s, d) && amount_of[i] <= 0;
            if (d->active) burn(s, d, p, dt * d->satisfied);
            break;
        case DEVICE_BATTERY:
            d->stored = clampf(d->stored + (n->charge * minf(maxf(0, p->power_store - d->stored) / hours, p->power_store * BATTERY_RATE)
                                            - n->discharge * minf(d->stored / hours, p->power_store * BATTERY_RATE)) * hours, 0, p->power_store);
            d->satisfied = p->power_store > 0 ? d->stored / p->power_store : 0;
            d->active = d->stored > 0;
            break;
        default:
            d->satisfied = amount_of[i] > 0 ? n->share : 0;
            d->starved = amount_of[i] > 0 && n->share < 0.99f;
        }
    }
}

/* 0..1: how well a device runs. Those without a plug always do. */
static float run_share(const sim *s, const device *d, const piece_def *p) {
    if (!is_on(s, d)) return 0;
    return p->power < 0 ? (d->satisfied > 0.1f ? d->satisfied : 0) : 1;
}

/* --- water --- */

typedef struct water_sum { float stored, room, made, want, share, level; u8 raw, dirty; } water_sum;


/* Tanks of one network share one level. Nothing is lost but what does not fit. */
static void water_step(sim *s, float dt) {
    static water_sum sum[MAX_DEVICES];
    static float want_of[MAX_DEVICES];
    const float minutes = dt / 60;
    memset(sum, 0, sizeof sum[0] * (size_t)s->device_top);
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        want_of[i] = 0;
        if (!d->used || d->water_net == NONE16) continue;
        const piece_def *p = def_of(s, d);
        const float cap = water_capacity(d, p);
        water_sum *n = &sum[d->water_net];
        n->raw |= is_raw(d);
        n->dirty |= d->filter == 1 && d->water_stored > 0.01f;
        if (d->kind == DEVICE_PUMP) {
            const float share = d->timer > 0 ? run_share(s, d, p) : 0;
            n->made += maxf(0, p->water) * share * minutes;
            d->active = share > 0;
        }
        if (d->kind == DEVICE_RAIN_COLLECTOR) {
            const float rain = s->weather.rain * maxf(0, d->timer);
            n->made += (p->water > 0 ? p->water : 4) * rain * minutes;
            d->active = rain > 0;
        }
        if (is_tank(d)) { n->stored += d->water_stored; n->room += cap; }
        if (drinks(d, p)) n->want += want_of[i] = minf(maxf(0, cap - d->water_stored), 10 * maxf(1, fabsf(p->water)) * minutes);
        if (d->kind == DEVICE_PURIFIER && N.raw_net[i] != NONE16) {
            want_of[i] = minf(maxf(0, cap - d->water_stored), (p->water != 0 ? fabsf(p->water) : 6) * run_share(s, d, p) * minutes);
            sum[N.raw_net[i]].want += want_of[i];
        }
    }
    for (int i = 0; i < s->device_top; i++) {
        water_sum *n = &sum[i];
        const float have = n->stored + n->made;
        n->share = n->want > 0 ? minf(1, have / n->want) : 0;
        const float left = minf(maxf(0, have - n->want * n->share), maxf(n->room, n->stored));
        n->level = n->room > 0 ? left / n->room : 0;
        n->dirty |= n->raw;
    }
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        if (!d->used || d->water_net == NONE16) continue;
        const piece_def *p = def_of(s, d);
        const water_sum *n = &sum[d->water_net];
        if (is_tank(d)) d->water_stored = n->level * water_capacity(d, p);
        if (drinks(d, p)) d->water_stored += want_of[i] * n->share;
        if (d->kind == DEVICE_PURIFIER) {
            const float got = N.raw_net[i] != NONE16 ? want_of[i] * sum[N.raw_net[i]].share : 0;
            d->water_stored += got;
            d->active = got > 0;
        }
        d->filter = d->kind == DEVICE_FARM_PLOT ? d->filter : n->dirty;
        if (d->kind == DEVICE_STATION && p->water < 0) {
            if (d->queue[0].count) d->water_stored = maxf(0, d->water_stored + p->water * minutes);
            d->starved |= d->queue[0].count && d->water_stored <= 0;
        }
    }
}

/* Collectors and purifiers with a box keep a few bottles filled there. A purifier also cleans bottles of dirty water. */
static void bottle_step(sim *s, device *d, const piece_def *p) {
    enum { KEEP = 6 };
    const int out = device_water_dirty(s, (u32)(d - s->devices)) ? N.dirty_item : N.clean_item;
    if (d->container == NONE16 || out < 0) return;
    container *bin = &s->containers[d->container];
    if (d->kind == DEVICE_PURIFIER && N.dirty_item >= 0 && run_share(s, d, p) > 0 && d->water_stored + BOTTLE <= water_capacity(d, p)) {
        const int got = slots_take(bin->slot, bin->slots, N.dirty_item, 1);
        d->water_stored += (float)got * BOTTLE;
        if (got) d->active = 1;
    }
    if (d->water_stored < BOTTLE || slots_count(bin->slot, bin->slots, out) >= KEEP) return;
    item_stack one = stack_make(s->c, out, 1, 50);
    if (!slots_add(s->c, bin->slot, bin->slots, &one)) d->water_stored -= BOTTLE;
}

int device_water_dirty(const sim *s, u32 i) {
    return used(s, i) && (is_raw(&s->devices[i]) || (is_tank(&s->devices[i]) && s->devices[i].filter == 1));
}

/* --- farm plots --- */

static int is_plant(const content *c, u16 item, int edible) {
    const item_def *d = &c->items[item];
    if (d->kind != ITEM_CONSUMABLE && d->kind != ITEM_MATERIAL) return 0;
    if (d->food > 0 || d->drink > 0 || d->heal > 0 || d->cure_infection > 0 || d->cure_toxin > 0 || d->stop_bleeding > 0) return 1;
    return d->material < c->material_count && c->materials[d->material].classes & (1u << MC_fiber | 1u << MC_organic | (edible ? 0 : 1u << MC_wood));
}
/* What grows is food, herbs or fibre that is picked by hand from something that is all plant: berries, but no eggs. */
static int can_grow(const content *c, u16 item) {
    if (item >= c->item_count || !is_plant(c, item, 1)) return 0;
    for (int i = 0; i < c->node_count; i++) {
        const node_def *n = &c->nodes[i];
        int here = 0, pure = n->pickup;
        for (int k = 0; k < 7; k++) {
            const amount a = k < 4 ? n->yield[k] : n->finish[k - 4];
            if (!a.count || a.item >= c->item_count) continue;
            here |= a.item == item;
            pure &= is_plant(c, a.item, 0);
        }
        if (here && pure) return 1;
    }
    return 0;
}

static float plot_growth(const sim *s, const device *d) {
    const float sun = maxf(0, d->timer) * sqrtf(maxf(0, sun_height(s->time))) * (1 - 0.5f * s->weather.cloud) * (1 - 0.7f * s->weather.dust);
    const float warm = smoothf(3, 14, d->temperature) * (1 - smoothf(32, 45, d->temperature));
    return d->water_stored > 0 ? maxf(sun, d->aim_yaw) * warm : 0;
}

/* One plant from the container is set, PLOT_YIELD come back. `progress` 0 = nothing planted, 1 = ripe. */
static void plot_step(sim *s, device *d, const piece_def *p, float dt) {
    container *bin = d->container == NONE16 ? 0 : &s->containers[d->container];
    const vec3 pos = s->pieces[d->piece].pos;
    d->temperature = air_at(s, d);
    d->water_stored = minf(water_capacity(d, p), d->water_stored + s->weather.rain * maxf(0, d->timer) * 3 * dt / 60);
    d->active = 0;
    if (d->progress <= 0 && bin) {
        for (int i = 0; i < bin->slots; i++) {
            item_stack *st = &bin->slot[i];
            if (stack_empty(st) || !can_grow(s->c, st->item)) continue;
            d->filter = st->item;
            if (!--st->count) *st = EMPTY_STACK;
            d->progress = 1e-6f;
            break;
        }
    }
    if (d->progress <= 0 || d->filter >= s->c->item_count) { d->starved = 0; return; }
    const float rate = plot_growth(s, d);
    d->starved = d->water_stored <= 0;
    d->active = rate > 0;
    d->water_stored = maxf(0, d->water_stored - (p->water < 0 ? -p->water : 0.5f) * dt / 60 * (d->progress < 1));
    d->progress = minf(1, d->progress + rate * dt / PLOT_SECONDS);
    if (d->progress < 1) return;
    item_stack crop = stack_make(s->c, d->filter, PLOT_YIELD, 60);
    if (bin) {
        const container before = *bin;
        if (slots_add(s->c, bin->slot, bin->slots, &crop)) { *bin = before; return; }     /* waits for room */
    } else drop_spawn(s, crop, v3_add(pos, v3(0, 0.6f, 0)), v3(0, 1, 0));
    d->progress = 0;
}

/* --- items --- */

static int push_budget;

/* Offers one item to everything behind a conveyor. Returns 1 once it is taken. */
static int push(sim *s, u32 mover, const item_stack *one) {
    const device *m = &s->devices[mover];
    if (--push_budget < 0 || run_share(s, m, def_of(s, m)) <= 0) return 0;
    if (m->filter < s->c->item_count && m->filter != one->item) return 0;
    const int first = N.first_out[mover], n = N.first_out[mover + 1] - first;
    for (int k = 0; k < n; k++) {
        const u16 to = N.out[first + (int)((s->tick / STEP + (u32)k) % (u32)n)];       /* takes turns */
        device *d = &s->devices[to];
        if (d->container != NONE16) {
            if ((d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) && !is_fuel(s, d, one->item)) continue;
            if (d->kind == DEVICE_FARM_PLOT && !can_grow(s->c, one->item)) continue;
            container *bin = &s->containers[d->container];
            item_stack st = *one;
            if (!slots_add(s->c, bin->slot, bin->slots, &st)) return 1;
        } else if (is_mover(d) && push(s, to, one)) return 1;
    }
    return 0;
}

/* Moves one item out of a container into the mover's own bin or onwards. */
static int move_one(sim *s, u32 mover, u32 from, int into_mover) {
    const device *src = &s->devices[from], *m = &s->devices[mover];
    container *bin = &s->containers[src->container];
    for (int i = 0; i < bin->slots; i++) {
        item_stack *st = &bin->slot[i];
        if (stack_empty(st)) continue;
        if (m->filter < s->c->item_count ? m->filter != st->item : burns_fuel(src, def_of(s, src)) && is_fuel(s, src, st->item)) continue;   /* leaves the fuel */
        if (src->kind == DEVICE_FARM_PLOT && slots_count(bin->slot, bin->slots, st->item) < 2) continue;                                /* and a plant to set */
        item_stack one = *st;
        one.count = 1;
        push_budget = 64;
        if (into_mover) {
            container *own = &s->containers[m->container];
            item_stack left = one;
            if (slots_add(s->c, own->slot, own->slots, &left)) continue;
        } else if (!push(s, mover, &one)) continue;
        if (!--st->count) *st = EMPTY_STACK;
        return 1;
    }
    return 0;
}

static void mover_step(sim *s, u32 i, float dt) {
    device *d = &s->devices[i];
    const piece_def *p = def_of(s, d);
    const float share = run_share(s, d, p);
    d->timer = maxf(0, d->timer - dt);
    d->progress = minf(4, d->progress + (p->item_rate > 0 ? p->item_rate : 1) * share * dt);
    const int first = N.first_in[i], n = N.first_in[i + 1] - first, own = d->container != NONE16;
    while (d->progress >= 1 && share > 0) {
        int moved = 0;
        if (own) moved = move_one(s, i, i, 0);
        for (int k = 0; k < n && (own || !moved); k++) {
            const u16 from = N.in[first + (int)((s->tick / STEP + (u32)k) % (u32)n)];
            if (s->devices[from].container == NONE16 || is_mover(&s->devices[from])) continue;     /* that conveyor pushes by itself */
            if (move_one(s, i, from, own)) { moved = 1; break; }
        }
        if (!moved) { d->progress = 1; break; }
        d->progress -= 1;
        d->timer = 1;
    }
    d->active = d->timer > 0;
}

/* --- each device --- */

static int near_water(const sim *s, vec3 pos) {
    const float level = SEA_LEVEL + maxf(0, s->weather.flood);
    if (pos.y - level > 5) return 0;
    for (int i = 0; i < 17; i++) {
        const float r = i ? (i & 1 ? 3 : 6) : 0, a = (float)i * (PI_F / 8);
        if (terrain_height(s->ground, pos.x + r * cosf(a), pos.z + r * sinf(a)) < level - 0.1f) return 1;
    }
    return 0;
}

static float lamp_light(const sim *s, vec3 pos) {
    float best = 0;
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (!d->used || d->kind != DEVICE_LIGHT || !d->active) continue;
        const float r = minf(6, def_of(s, d)->light_radius), l = v3_dist(s->pieces[d->piece].pos, pos);
        if (l < r) best = maxf(best, (def_of(s, d)->power < 0 ? d->satisfied : 0.3f) * minf(1, 1.5f * (1 - l / r)));
    }
    return best * 0.8f;
}

/* Now and then: what does the place offer? */
static void look_around(sim *s, device *d) {
    const vec3 pos = v3_add(s->pieces[d->piece].pos, v3(0, 0.1f, 0));
    const u32 body = s->pieces[d->piece].body;
    switch (d->kind) {
    case DEVICE_SOLAR: case DEVICE_WIND: case DEVICE_RAIN_COLLECTOR: d->timer = roof_above(s, pos, body) ? 0 : 1; break;
    case DEVICE_FARM_PLOT: d->timer = roof_above(s, pos, body) ? 0 : 1; d->aim_yaw = lamp_light(s, pos); break;
    case DEVICE_PUMP: d->timer = near_water(s, pos) ? 1 : 0; break;
    case DEVICE_ALARM: {
        const piece_def *p = def_of(s, d);
        const float range = p->range > 0 ? p->range : 30;
        int seen = 0;
        if (run_share(s, d, p) > 0)
            for (int i = 0; i < s->creature_top && !seen; i++) {
                const creature *c = &s->creatures[i];
                seen = c->used && c->mode != CM_DEAD && s->c->creatures[c->def].mind != MIND_PREY && v3_dist(c->body.pos, pos) < range;
            }
        if (seen && !d->active) sim_message_at(s, pos, "Alarm: something is near the base");
        d->active = (u8)seen;
        break;
    }
    default: break;
    }
}

/* Moves towards a target, faster the further away. */
static float approach(float v, float target, float dt, float seconds) { return v + (target - v) * (1 - expf(-dt / seconds)); }

static void device_step(sim *s, u32 i, float dt, float real_dt) {
    device *d = &s->devices[i];
    const piece_def *p = def_of(s, d);
    const float share = run_share(s, d, p);
    switch (d->kind) {
    case DEVICE_LIGHT: d->active = share > 0 && burn(s, d, p, dt); if (p->power >= 0) d->starved = !d->active; break;
    case DEVICE_HEATER: case DEVICE_COOLER: {
        d->active = share > 0 && wants_climate(s, d) && burn(s, d, p, dt);
        /* Hot enough to warm whoever stands next to it, also outdoors. */
        const float air = air_at(s, d);
        const float hot = d->kind == DEVICE_HEATER && d->active ? (p->max_temperature > 0 ? p->max_temperature : 150) : air;
        d->temperature = approach(d->temperature, hot, dt, hot > d->temperature ? 5 : 20);
        break;
    }
    case DEVICE_STATION: {
        const int busy = d->queue[0].count > 0, fire = p->heat > 0 || p->light_radius > 0;
        int lit = share > 0 && (busy || (fire && p->power >= 0));
        if (p->max_temperature > 0) {
            if (lit) lit = burn(s, d, p, real_dt);
            const float air = air_at(s, d);
            const float top = maxf(air, p->max_temperature * minf(1, (p->power < 0 ? share : 1) * 1.05f));
            if (lit) d->temperature = minf(top, approach(d->temperature, top * 1.1f, real_dt, 20));
            else d->temperature = approach(d->temperature, air, real_dt, 90);
            if (!lit && busy) d->starved = 1;
            else if (p->power >= 0) d->starved = 0;
        }
        d->active = (u8)lit;
        if (busy && p->power >= 0 && d->queue[0].recipe < s->c->recipe_count && s->c->recipes[d->queue[0].recipe].power > 0) d->active = lit && d->satisfied > 0.1f;
        break;
    }
    case DEVICE_CONVEYOR: case DEVICE_SORTER: mover_step(s, i, real_dt); break;
    case DEVICE_FARM_PLOT: plot_step(s, d, p, dt); break;
    case DEVICE_RAIN_COLLECTOR: case DEVICE_PURIFIER: bottle_step(s, d, p); break;
    case DEVICE_AIR_FILTER: case DEVICE_SHIELD: d->active = share > 0; break;
    case DEVICE_CLIMATE_CORE: d->active = p->power >= 0 || share > 0.95f; break;
    case DEVICE_SWITCH: d->active = is_on(s, d); break;
    default: break;                                    /* combat.c runs the turrets */
    }
    if (!is_on(s, d)) d->starved = 0;
}

void network_tick(sim *s) {
    if (s->network_dirty || N.key != s->derived_key || !s->derived_key) rebuild(s);
    if (s->tick % STEP || !s->device_top) return;
    const u32 step = (u32)(s->tick / STEP);
    const float real_dt = STEP * SIM_DT, dt = real_dt * sim_rate(s);
    for (int i = 0; i < s->device_top; i++) {
        device *d = &s->devices[i];
        if (d->used && (((u32)i + step) % SLOW == 0 || d->timer < 0)) look_around(s, d);
    }
    power_step(s, dt);
    water_step(s, dt);
    for (int i = 0; i < s->device_top; i++) if (s->devices[i].used) device_step(s, (u32)i, dt, real_dt);
}

net_info network_info(const sim *s, u32 index, link_kind kind) {
    net_info info = { 0 };
    if (!used(s, index)) return info;
    if (kind == LINK_ITEM) {
        for (int i = 0; i < s->link_top; i++) info.devices += s->links[i].used && s->links[i].kind == LINK_ITEM && (s->links[i].a == index || s->links[i].b == index);
        info.made = info.used = def_of(s, &s->devices[index])->item_rate;
        return info;
    }
    const u16 net = kind == LINK_POWER ? s->devices[index].power_net : s->devices[index].water_net;
    if (net == NONE16) return info;
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (!d->used) continue;
        const piece_def *p = def_of(s, d);
        if (kind == LINK_POWER && d->power_net == net) {
            info.devices++;
            if (d->kind == DEVICE_SOLAR || d->kind == DEVICE_WIND || d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) info.made += maxf(0, p->power) * d->satisfied;
            else if (d->kind == DEVICE_BATTERY) { info.stored += d->stored; info.capacity += p->power_store; }
            else if (d->satisfied > 0) info.used += demand_of(s, d, p) * d->satisfied;
        } else if (kind == LINK_WATER && d->water_net == net) {
            info.devices++;
            if (d->kind == DEVICE_PUMP) info.made += maxf(0, p->water) * (d->timer > 0 ? run_share(s, d, p) : 0);
            if (d->kind == DEVICE_RAIN_COLLECTOR) info.made += (p->water > 0 ? p->water : 4) * s->weather.rain * maxf(0, d->timer);
            if (d->kind == DEVICE_PURIFIER && d->active) info.made += (p->water != 0 ? fabsf(p->water) : 6) * run_share(s, d, p);
            if (is_tank(d)) { info.stored += d->water_stored; info.capacity += water_capacity(d, p); }
            if (d->kind == DEVICE_FARM_PLOT && d->progress > 0) info.used += p->water < 0 ? -p->water : 0.5f;
            else if (d->kind == DEVICE_STATION && d->queue[0].count) info.used += maxf(0, -p->water);
        }
    }
    return info;
}

/* --- commands --- */

static void cmd_link(sim *s, u32 who, const sim_cmd *cmd) {
    u32 a = cmd->a, b = cmd->b;
    const char *why = 0;
    char text[64];
    if (!used(s, a) || !used(s, b) || cmd->n > LINK_ITEM) return;
    if (cmd->n == LINK_WATER && s->devices[a].kind == DEVICE_PURIFIER && is_raw(&s->devices[b])) { a = cmd->b; b = cmd->a; }   /* raw water only goes in */
    const device *da = &s->devices[a], *db = &s->devices[b];
    const vec3 pa = s->pieces[da->piece].pos, pb = s->pieces[db->piece].pos;
    int slot = 0;
    while (slot < s->link_top && s->links[slot].used) slot++;
    if (a == b) why = "Pick two different devices";
    else if (!takes_link(da, def_of(s, da), (int)cmd->n) || !takes_link(db, def_of(s, db), (int)cmd->n)) {
        static const char *const lacks[] = { [LINK_POWER] = "power", [LINK_WATER] = "water", [LINK_ITEM] = "item" };
        const piece_def *const p = def_of(s, takes_link(da, def_of(s, da), (int)cmd->n) ? db : da);
        snprintf(text, sizeof text, "%.36s has no %s connection", p->name, lacks[cmd->n]);
        why = text;
    }
    else if (cmd->n == LINK_ITEM && !is_mover(da) && !is_mover(db)) why = "Items need a conveyor or sorter in between";
    else if (v3_dist(pa, pb) > LINK_RANGE) why = "Too far apart, 25 m at most";
    else if (slot >= MAX_LINKS) why = "Too many links";
    for (int i = 0; i < s->link_top && !why; i++) {
        const link *l = &s->links[i];
        if (l->used && l->kind == cmd->n && ((l->a == a && l->b == b) || (cmd->n == LINK_POWER && l->a == b && l->b == a))) why = "Already linked";
    }
    if (why) { sim_message(s, who, "%s", why); return; }
    s->links[slot] = (link){ 1, (u8)cmd->n, (u16)a, (u16)b };
    s->link_top = maxi(s->link_top, slot + 1);
    s->network_dirty = 1;
    sim_emit_by(s, who, EV_LINKED, pa, a, (u16)cmd->n, 1)->pos2 = pb;
}

/* Wiring and filters are for whoever may change the thing, a switch for whoever may use it */
static int allowed(sim *s, u32 who, const sim_cmd *cmd, u32 dev, right_kind what) {
    if (cmd->trusted || !used(s, dev) || sim_may(s, who, s->devices[dev].piece, what)) return 1;
    sim_message(s, who, "This is not yours");
    return 0;
}

/* Who may reach what is decided before this (sim_cmd_check); here are the rules of the network itself */
void network_command(sim *s, u32 who, const sim_cmd *cmd) {
    if (cmd->kind == CMD_LINK) { if (allowed(s, who, cmd, cmd->a, RIGHT_CHANGE) && allowed(s, who, cmd, cmd->b, RIGHT_CHANGE)) cmd_link(s, who, cmd); return; }
    if (!used(s, cmd->a) || !allowed(s, who, cmd, cmd->a, cmd->kind == CMD_TOGGLE_DEVICE ? RIGHT_USE : RIGHT_CHANGE)) return;
    device *d = &s->devices[cmd->a];
    piece *p = &s->pieces[d->piece];
    switch (cmd->kind) {
    case CMD_UNLINK: {
        int n = 0;
        for (int i = 0; i < s->link_top; i++) if (s->links[i].used && (s->links[i].a == cmd->a || s->links[i].b == cmd->a)) { s->links[i].used = 0; n++; }
        if (!n) return;
        s->network_dirty = 1;
        sim_emit_by(s, who, EV_LINKED, p->pos, cmd->a, NONE16, 0);
        break;
    }
    case CMD_TOGGLE_DEVICE:
        p->on = !p->on;
        if (d->kind == DEVICE_SWITCH) s->network_dirty = 1;
        sim_emit_by(s, who, EV_SWITCH, p->pos, cmd->a, p->def, p->on);
        break;
    case CMD_SET_FILTER:
        if (is_mover(d)) d->filter = cmd->b < (u32)s->c->item_count ? (u16)cmd->b : NONE16;
        break;
    default: break;
    }
}
