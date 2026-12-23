/* What a machine lacks, does, has left and gives, by the rules of network.c. Online a panel is only told of the machine
 * that is open, so everything about others comes from what one sees from outside. */
#include "ui/screens.h"
#include <stdio.h>

enum { ROD = 3600 };                                        /* fuel that burns longer is for reactors only (network.c) */

int machine_burns(const piece_def *p) { return p->device == DEVICE_GENERATOR || p->device == DEVICE_REACTOR || (p->max_temperature > 0 && p->power >= 0); }

float machine_fuel(const sim *s, u32 dev) {
    const device *const d = &s->devices[dev];
    float left = d->fuel;
    if (d->container >= MAX_CONTAINERS) return left;
    const container *const k = &s->containers[d->container];
    for (int i = 0; i < k->slots; i++) {
        const float one = stack_empty(&k->slot[i]) ? 0 : s->c->items[k->slot[i].item].fuel;
        if (one > 0 && (one >= ROD) == (d->kind == DEVICE_REACTOR)) left += one * (float)k->slot[i].count;
    }
    return left;
}

/* Could anything on its grid give power? What it gives now tells nothing: nothing is made that nobody asks for. The
 * cables are followed here, because online the nets have no numbers */
int machine_powered(const sim *s, u32 dev) {
    static u8 on[MAX_DEVICES];
    static u32 of = NONE32; static float at; static int is;
    if (of == dev && g.time >= at && g.time < at + 0.25f) return is;
    of = dev; at = g.time; is = 0;
    memset(on, 0, sizeof on);
    on[dev] = 1;
    for (int grew = 1; grew;) {
        grew = 0;
        for (int i = 0; i < s->link_top; i++) {
            const link *const l = &s->links[i];
            if (!l->used || l->kind != LINK_POWER || l->a >= MAX_DEVICES || l->b >= MAX_DEVICES || on[l->a] == on[l->b]) continue;
            const device *const a = &s->devices[l->a], *const b = &s->devices[l->b];
            if (!a->used || !b->used || (a->kind == DEVICE_SWITCH && !s->pieces[a->piece].on) || (b->kind == DEVICE_SWITCH && !s->pieces[b->piece].on)) continue;
            on[l->a] = on[l->b] = 1;
            grew = 1;
        }
    }
    for (int i = 0; i < s->device_top && !is; i++) {
        const device *const d = &s->devices[i];
        if (!on[i] || !d->used) continue;
        if (d->kind == DEVICE_SOLAR || d->kind == DEVICE_WIND || d->kind == DEVICE_BATTERY) is = d->active;
        else if (d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) is = s->pieces[d->piece].on && !d->starved;
    }
    return is;
}

static int slots_free(const container *k) { int n = 0; for (int i = 0; i < k->slots; i++) n += stack_empty(&k->slot[i]); return n; }

static int linked(const sim *s, u32 dev, link_kind kind) {
    for (int i = 0; i < s->link_top; i++) if (s->links[i].used && s->links[i].kind == kind && (s->links[i].a == dev || s->links[i].b == dev)) return 1;
    return 0;
}

const char *machine_time(float seconds) {
    static char text[24];
    if (seconds < 100) snprintf(text, sizeof text, "%.0f s", (double)seconds);
    else if (seconds < 100 * 60) snprintf(text, sizeof text, "%.0f min", (double)(seconds / 60));
    else snprintf(text, sizeof text, "%.0f h", (double)(seconds / 3600));
    return text;
}

static float holds(const device *d, const piece_def *p) { return p->water_store > 0 ? p->water_store : d->kind == DEVICE_PURIFIER ? 20 : d->kind == DEVICE_FARM_PLOT ? 5 : 0; }

static const char *doing(const sim *s, u32 dev, const piece_def *p, color *c) {
    static char text[96];
    const device *const d = &s->devices[dev];
    *c = C_ACCENT;
    if (!s->pieces[d->piece].on) return "Turned off";
    if (d->kind == DEVICE_FARM_PLOT) {
        if (d->progress <= 0 || d->filter >= s->c->item_count) return "Nothing grows here. Put in a plant: berries, herbs, fibre";
        snprintf(text, sizeof text, d->progress >= 1 ? "%s is ripe, but there is no room for it" : d->water_stored <= 0 ? "%s, %.0f%% grown. It is dry" : d->active ? "%s, %.0f%% grown" : "%s, %.0f%% grown. Too dark or too cold now",
                 s->c->items[d->filter].name, (double)(d->progress * 100));
        if (d->progress < 1 && d->active) *c = C_GOOD;
        return text;
    }
    if (d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) {
        if (machine_fuel(s, dev) <= 0) return d->kind == DEVICE_REACTOR ? "No fuel. It runs on fuel rods" : "No fuel. Put in wood, coal or oil";
        if (d->active) { *c = C_GOOD; return "Running"; }
        return linked(s, dev, LINK_POWER) ? "Ready. Nothing on the grid needs power now" : "Not connected. In build mode Q leads to the power line";
    }
    if (p->power < 0 && !machine_powered(s, dev)) return linked(s, dev, LINK_POWER) ? "No power on its grid" : "Needs power. In build mode Q leads to the power line";
    if (d->active) *c = C_GOOD;
    switch (d->kind) {
    case DEVICE_PURIFIER:
        if (d->active) return "Cleaning water";
        if (d->water_stored >= holds(d, p) * 0.97f) { *c = C_GOOD; return "Full of clean water"; }
        return linked(s, dev, LINK_WATER) ? "No dirty water comes in" : "Pipe a pump or a rain collector to it, or put in bottles of dirty water";
    case DEVICE_COOLER: return d->active ? "Cooling" : "Resting";
    case DEVICE_CONVEYOR: case DEVICE_SORTER: *c = C_GOOD; return "Running";
    case DEVICE_TURRET:
        if (d->container < MAX_CONTAINERS && slots_free(&s->containers[d->container]) == s->containers[d->container].slots) return "No ammunition";
        *c = C_GOOD; return d->target != NONE32 ? "Firing" : "Watching";
    default: return "";
    }
}

/* Under the slots of the open machine. Returns the height it took */
float machine_state(sim *s, float x, float y, float w, u32 dev) {
    const device *const d = &s->devices[dev];
    const piece_def *const p = &s->c->pieces[s->pieces[d->piece].def];
    if (d->kind == DEVICE_CONTAINER || d->kind == DEVICE_STATION) return 0;
    const float top = y;
    color c;
    const char *const what = doing(s, dev, p, &c);
    if (what[0]) y += ui_wrap(x, y, w, 17, c, what) + 8;
    if (p->power > 0) {
        ui_textf(x, y, 15, C_DIM, LEFT, "Gives  %.0f of %.0f W", (double)(p->power * d->satisfied), (double)p->power);
        ui_bar((rect){ x, y + 21, w, 8 }, d->satisfied, C_GOOD);
        y += 38;
    } else if (p->power < 0) { ui_textf(x, y, 15, C_DIM, LEFT, d->satisfied <= 0 || d->satisfied > 0.95f || !s->pieces[d->piece].on ? "Takes  %.0f W" : "Takes  %.0f W, gets %.0f%% of it", (double)-p->power, (double)(d->satisfied * 100)); y += 24; }
    if (d->kind == DEVICE_GENERATOR || d->kind == DEVICE_REACTOR) {
        const float left = machine_fuel(s, dev), load = d->active ? maxf(d->satisfied, 0.01f) : 1;
        ui_textf(x, y, 15, left > 0 ? C_DIM : C_BAD, LEFT, left <= 0 ? "Fuel  none" : d->active && load < 0.99f ? "Fuel for %s at this load" : "Fuel for %s at full load", machine_time(left / load));
        y += 24;
    }
    const float cap = holds(d, p);
    if (cap > 0) {
        ui_textf(x, y, 15, C_DIM, LEFT, "Water  %.1f of %.0f l%s", (double)d->water_stored, (double)cap, d->kind == DEVICE_PURIFIER ? ", clean" : "");
        ui_bar((rect){ x, y + 21, w, 8 }, d->water_stored / cap, C_COLD);
        y += 38;
    }
    if (d->kind == DEVICE_PURIFIER) { ui_textf(x, y, 15, C_DIM, LEFT, "Gives  %.0f l a minute. Clean bottles appear above", (double)fabsf(p->water)); y += 24; }
    if (d->kind == DEVICE_CONVEYOR || d->kind == DEVICE_SORTER) { ui_textf(x, y, 15, C_DIM, LEFT, "Moves  %.0f items a minute", (double)(maxf(p->item_rate, 1) * 60)); y += 24; }
    if (p->power != 0 && ui_button((rect){ x, y + 4, 120, 30 }, s->pieces[d->piece].on ? "Turn off" : "Turn on", 1)) app_cmd(CMD_TOGGLE_DEVICE, dev, 0, 0);
    return y + (p->power != 0 ? 44 : 0) - top;
}

/* What drew the raiders to the base at a place, weighed like raid_heat of creatures.c. Shots count there too, but nobody
 * keeps a record of them */
const char *raid_cause(const sim *s, vec3 at) {
    enum { NEAR = 60 };
    static char text[96];
    float built = 0, runs = 0, most = 0;
    const piece_def *loudest = 0;
    for (int i = 0; i < s->piece_top; i++) {
        const piece *const p = &s->pieces[i];
        if (!p->used || v3_dist(p->pos, at) > NEAR) continue;
        const piece_def *const d = &s->c->pieces[p->def];
        built += 1 + 2.0f * d->tier + (d->device != DEVICE_NONE ? 6 : 0);
        if (p->device >= MAX_DEVICES || !s->devices[p->device].used || !s->devices[p->device].active) continue;
        const float one = d->noise * 0.2f + maxf(d->heat, 0) * 0.002f;
        runs += one;
        if (one > most) { most = one; loudest = d; }
    }
    if (loudest && minf(runs, 30) > minf(built * 0.08f, 40)) snprintf(text, sizeof text, "Your %c%s drew them. Get behind walls.", loudest->name[0] | 32, loudest->name + 1);
    else snprintf(text, sizeof text, built > 0 ? "What you have built is seen from afar. Get behind walls." : "They know where you are. Get behind walls.");
    return text;
}
