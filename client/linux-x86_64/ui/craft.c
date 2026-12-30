#include "ui/screens.h"
#include <stdio.h>

static int recipe = -1, tab = -1, many = 1, only_possible;
static u16 chosen[6]; static float scroll, side_scroll; static char filter[32]; static int filter_focus;

void craft_select(int r) { recipe = r; many = 1; for (int i = 0; i < 6; i++) chosen[i] = NONE16; }

void craft_closed(void) { filter[0] = 0; filter_focus = 0; }

static int has_text(const char *s, const char *needle) {
    if (!*needle) return 1;
    for (; *s; s++) {
        int i = 0;
        while (needle[i] && (s[i] | 32) == (needle[i] | 32)) i++;
        if (!needle[i]) return 1;
    }
    return 0;
}

static void ingredient_name(const content *c, const ingredient *q, char *out, size_t size) {
    if (q->item != NONE16) { snprintf(out, size, "%s", c->items[q->item].name); return; }
    size_t n = (size_t)snprintf(out, size, "Any ");
    int first = 1;
    for (int i = 0; i < MC_COUNT && n < size; i++) if (q->classes >> i & 1) { n += (size_t)snprintf(out + n, size - n, "%s%s", first ? "" : " or ", material_class_names[i]); first = 0; }
    const struct { const char *n; float v; } need[] = { { "hardness", q->min_hardness }, { "flexibility", q->min_flexibility }, { "conductivity", q->min_conductivity }, { "heat resistance", q->min_heat_resist }, { "insulation", q->min_insulation } };
    for (size_t i = 0; i < COUNT(need) && n < size; i++) if (need[i].v > 0) n += (size_t)snprintf(out + n, size - n, ", %s %.0f+", need[i].n, (double)need[i].v);
}

/* Everything on the screen asks for it, many times a frame */
const stock_list *chests_around(const sim *s) {
    static stock_list k;
    static const sim *of; static u64 tick; static float at = -1;
    if (of != s || tick != s->tick || at != g.time) { of = s; tick = s->tick; at = g.time; stock_open(s, g.me, &k); }
    return &k;
}
void have_text(char *out, size_t size, int own, int need, int stored) { snprintf(out, size, stored ? "%d of %d (%d in chests)" : "%d of %d", own, need, stored); }

int craft_have(const sim *s, const ingredient *q) {
    int n = ingredient_stored(s->c, q, chests_around(s));
    for (int i = 0; i < BAG_SLOTS; i++) if (!stack_empty(&me()->bag[i]) && ingredient_matches(s->c, q, &me()->bag[i])) n += me()->bag[i].count;
    return n;
}

/* Where in the world it comes from: what hands can take first, then what needs a tool. Empty when nature has none */
static int gives(const content *c, const amount *a, int n, const ingredient *q) {
    for (int i = 0; i < n; i++) {
        if (!a[i].count || a[i].item >= c->item_count) continue;
        const item_stack st = stack_make(c, a[i].item, 1, 50);
        if (ingredient_matches(c, q, &st)) return 1;
    }
    return 0;
}
/* All that one plant or rock gives of an item in the end */
static float node_total(const node_def *d, u16 item) {
    float n = 0;
    for (int i = 0; i < 4; i++) if (d->yield[i].count && d->yield[i].item == item) n += (float)d->yield[i].count * d->hp;
    for (int i = 0; i < 3; i++) if (d->finish[i].count && d->finish[i].item == item) n += (float)d->finish[i].count;
    return n;
}

/* What bare hands can beat down and what gives far more than anything that is picked up: flax beside the bushes. -1 without */
int craft_best_source(const content *c, u16 item) {
    float hand = 0, most = 0;
    int best = -1;
    for (int i = 0; i < c->node_count && item != NONE16; i++) {
        const node_def *const d = &c->nodes[i];
        const float all = node_total(d, item);
        if (d->pickup) hand = maxf(hand, all); else if (!d->min_power && all > most) { most = all; best = i; }
    }
    return hand > 0 && most >= 3 * hand ? best : -1;
}

void craft_sources(const content *c, const ingredient *q, char *out, size_t size) {
    size_t n = 0;
    int listed = 0;
    out[0] = 0;
    const int best = craft_best_source(c, q->item);
    if (best >= 0) { n += (size_t)snprintf(out, size, "%s (most)", c->nodes[best].name); listed++; }
    for (int by_tool = 0; by_tool < 2 && !(by_tool && listed); by_tool++)
        for (int i = 0; i < c->node_count && listed < 3 && n < size; i++) {
            const node_def *const d = &c->nodes[i];
            const int hand = d->pickup || (d->branches && gives(c, d->finish, 1, q));
            if (hand == by_tool || !(gives(c, d->yield, 4, q) || gives(c, d->finish, 3, q)) || (n && strstr(out, d->name))) continue;
            n += (size_t)snprintf(out + n, size - n, "%s%s", listed++ ? ", " : "", d->name);
        }
}

const char *station_text(int station) {
    static char text[32];
    if (station == STATION_HAND) return "by hand";
    snprintf(text, sizeof text, "%s", station_names[station]);
    for (char *q = text; *q; q++) if (*q == '_') *q = ' ';
    return text;
}

static const char *a_or_an(char c) { return strchr("aeiouAEIOU", c) ? "an" : "a"; }

/* The simplest piece that is such a station */
static const piece_def *station_piece(const content *c, int station, int tier) {
    const piece_def *at = 0;
    for (int i = 0; i < c->piece_count; i++) if (c->pieces[i].station == station && c->pieces[i].station_tier >= tier && (!at || c->pieces[i].station_tier < at->station_tier)) at = &c->pieces[i];
    return at;
}
static size_t place_name(const content *c, const recipe_def *r, char *out, size_t size) {
    if (r->station == STATION_HAND) return (size_t)snprintf(out, size, "by hand");
    const piece_def *const at = station_piece(c, r->station, r->station_tier);
    const char *const name = at ? at->name : station_text(r->station);
    return (size_t)snprintf(out, size, "%s %c%s", a_or_an(name[0]), name[0] | 32, name + 1);
}

/* "made by hand", "made at a kiln or a forge", "made at a workbench, research Hafted tools first". Empty when no recipe
 * makes it. What one knows counts before what not, then the station that is built first */
static size_t made_where(const sim *s, const ingredient *q, char *out, size_t size) {
    const content *const c = s->c;
    int best[2] = { -1, -1 }, rank[2] = { 1 << 20, 1 << 20 };
    out[0] = 0;
    for (int i = 0; i < c->recipe_count; i++) {
        const recipe_def *const r = &c->recipes[i];
        if (!gives(c, r->outputs, r->output_count, q)) continue;
        const piece_def *const at = r->station == STATION_HAND ? 0 : station_piece(c, r->station, r->station_tier);
        int k = (recipe_known(s, g.me, i) ? 0 : 1000) + (at ? 1 + at->tier * 10 + (at->research != NONE16 ? 1 + c->research[at->research].era : 0) : 0);
        int n = i;
        for (int b = 0; b < 2; b++) {
            const int same = best[b] >= 0 && c->recipes[best[b]].station == c->recipes[n].station;
            if (k < rank[b]) { const int was = best[b], had = rank[b]; best[b] = n; rank[b] = k; if (same) break; n = was; k = had; if (n < 0) break; }
            else if (same) break;
        }
    }
    if (best[0] < 0) return 0;
    const recipe_def *const r = &c->recipes[best[0]];
    size_t n = (size_t)snprintf(out, size, r->station == STATION_HAND ? "made " : "made at ");
    if (n < size) n += place_name(c, r, out + n, size - n);
    const int two = best[1] >= 0 && (rank[1] < 1000) == (rank[0] < 1000) && r->station != STATION_HAND;
    if (two && n < size) { n += (size_t)snprintf(out + n, size - n, " or "); if (n < size) n += place_name(c, &c->recipes[best[1]], out + n, size - n); }
    if (rank[0] >= 1000 && r->research != NONE16 && n < size) n += (size_t)snprintf(out + n, size - n, ", research %s first", c->research[r->research].name);
    return n;
}

/* The same for one recipe, as a sentence of its own */
static void recipe_where(const sim *s, int i, char *out, size_t size) {
    const recipe_def *const r = &s->c->recipes[i];
    size_t n = (size_t)snprintf(out, size, r->station == STATION_HAND ? "Made " : "Made at ");
    if (n < size) n += place_name(s->c, r, out + n, size - n);
    if (!recipe_known(s, g.me, i) && r->research != NONE16 && n < size) snprintf(out + n, size - n, ", research %s first", s->c->research[r->research].name);
}

/* Where to get what is missing: ",  from: Fern", ",  made at a workbench", or nothing when nobody knows */
static void whence(const sim *s, const ingredient *q, char *out, size_t size) {
    const content *const c = s->c;
    char from[96], made[96];
    craft_sources(c, q, from, sizeof from);
    if (!made_where(s, q, made, sizeof made) || (from[0] && q->item == NONE16)) made[0] = 0;      /* any stone: the ground is enough of an answer */
    out[0] = 0;
    if (from[0]) snprintf(out, size, ",  from: %s%s%s", from, made[0] ? ", or " : "", made);
    else if (made[0]) snprintf(out, size, ",  %s", made);
    if (out[0]) return;
    size_t n = 0;
    int listed = 0;
    for (int i = 0; i < c->creature_count && listed < 3 && n < size; i++) {
        if (c->creatures[i].loot >= c->loot_count) continue;
        const loot_def *const l = &c->loot[c->creatures[i].loot];
        int has = 0;
        for (int k = 0; k < l->entry_count && !has; k++) has = gives(c, &(amount){ .item = l->entries[k].item, .count = 1 }, 1, q);
        if (has) n += (size_t)snprintf(out + n, size - n, "%s%s", listed++ ? ", " : ",  from: ", c->creatures[i].name);
    }
    for (int i = 0; i < c->loot_count && !listed; i++) for (int k = 0; k < c->loot[i].entry_count && !listed; k++)
        if (gives(c, &(amount){ .item = c->loot[i].entries[k].item, .count = 1 }, 1, q)) { snprintf(out, size, ",  found in ruins"); listed = 1; }
}

/* --- what a station lacks, by the rules of network.c and craft.c --- */

enum { LACKS_FUEL = 1, LACKS_POWER = 2, LACKS_WATER = 4 };
static u32 station_lacks(const sim *s, u32 dev) {
    const device *const d = &s->devices[dev];
    const piece_def *const p = &s->c->pieces[s->pieces[d->piece].def];
    return (machine_burns(p) && machine_fuel(s, dev) <= 0 ? LACKS_FUEL : 0) | (!machine_powered(s, dev) ? LACKS_POWER : 0) | (p->water < 0 && d->water_stored <= 0 ? LACKS_WATER : 0);
}
static const char *recipe_waits(const recipe_def *r, const piece_def *p, u32 lacks) {
    if (r->temperature > 0 && lacks & LACKS_FUEL) return p->station == STATION_CAMPFIRE ? "Needs fire" : "Needs fuel";
    if ((p->power < 0 || r->power > 0) && lacks & LACKS_POWER) return "Needs power";
    if (lacks & LACKS_WATER) return "Needs water";
    return 0;
}

static void queue_draw(sim *s, float x, float y, float w, u32 dev) {
    ui_text(x, y, 17, C_DIM, LEFT, "Queue");
    y += 26;
    int any = 0;
    for (int i = 0; i < QUEUE_LEN; i++) {
        const int hand = dev == NONE32;
        const u16 id = hand ? me()->craft[i].recipe : s->devices[dev].queue[i].recipe, n = hand ? me()->craft[i].count : s->devices[dev].queue[i].count;
        if (!n) continue;
        any = 1;
        const recipe_def *r = &s->c->recipes[id];
        const rect row = { x, y, w, 38 };
        ui_box(row, C_SLOT, 4);
        ui_model_icon((rect){ x + 4, y + 3, 32, 32 }, s->c->items[r->outputs[0].item].model, 0xffffffff);
        ui_textf(x + 44, y + 4, 15, C_TEXT, LEFT, n > 1 ? "%s x%u" : "%s", r->name, n);
        char wait[64] = "";
        if (!i && !hand) {
            const device *const d = &s->devices[dev];
            const piece_def *const p = &s->c->pieces[s->pieces[d->piece].def];
            const char *const lacks = recipe_waits(r, p, station_lacks(s, dev));
            if (lacks) snprintf(wait, sizeof wait, "Waits: %c%s", lacks[0] | 32, lacks + 1);
            else if (!s->pieces[d->piece].on) snprintf(wait, sizeof wait, "Waits: turned off");
            else if (r->temperature > 0 && d->temperature < r->temperature * 0.98f) snprintf(wait, sizeof wait, "Heating up, %.0f of %.0f\u00b0C", (double)d->temperature, (double)r->temperature);
        }
        if (wait[0]) ui_fit(x + 44, y + 22, w - 120, 13, C_ACCENT, wait);
        else if (!i) ui_bar((rect){ x + 44, y + 28, w - 120, 5 }, (hand ? me()->craft[0].progress : s->devices[dev].progress) / maxf(r->seconds, 0.01f), C_ACCENT);
        if (ui_button((rect){ x + w - 66, y + 6, 60, 26 }, "Cancel", 1)) app_cmd(CMD_CRAFT_CANCEL, (u32)i, dev, 0);
        y += 42;
    }
    if (!any) ui_text(x, y, 15, fade(C_DIM, 0.7f), LEFT, "Nothing in the works");
}

static void station_state(sim *s, float x, float y, float w, u32 dev) {
    const device *d = &s->devices[dev];
    const piece_def *p = &s->c->pieces[s->pieces[d->piece].def];
    ui_textf(x, y, 20, C_TEXT, LEFT, "%s", p->name);
    ui_textf(x + w, y + 3, 15, d->active ? C_GOOD : d->queue[0].count ? C_ACCENT : C_DIM, RIGHT, d->active ? "running" : d->queue[0].count ? "waiting" : "idle");
    y += 30;
    if (p->max_temperature > 0) {
        ui_textf(x, y, 15, C_DIM, LEFT, "Heat  %.0f of %.0f\u00b0C", (double)d->temperature, (double)p->max_temperature);
        ui_bar((rect){ x, y + 20, w, 8 }, d->temperature / p->max_temperature, C_ACCENT);
        y += 36;
    }
    if (d->fuel > 0 || p->max_temperature > 0) { ui_textf(x, y, 15, d->fuel > 0 ? C_DIM : C_BAD, LEFT, d->fuel > 0 ? "Fuel for %s" : "No fuel burning", machine_time(machine_fuel(s, dev))); y += 22; }
    const int powered = p->power >= 0 || machine_powered(s, dev);
    if (p->power < 0 && !d->active) { ui_textf(x, y, 15, powered ? C_DIM : C_BAD, LEFT, powered ? "Has power. Takes %.0f W at work" : "No power. Takes %.0f W at work", (double)-p->power); y += 22; }
    else if (p->power < 0) { ui_textf(x, y, 15, d->satisfied > 0.95f ? C_DIM : C_BAD, LEFT, "Power  %.0f%% of %.0f W", (double)(d->satisfied * 100), (double)-p->power); y += 22; }
    /* A switch only where there is something to switch: a bench has nothing, a fire without wood isn't lit */
    const int on = s->pieces[d->piece].on, fuel = machine_fuel(s, dev) > 0, burner = machine_burns(p);
    const char *const turn = on ? (d->active || d->queue[0].count) && (p->power < 0 || (burner && fuel)) ? "Turn off" : 0 : burner ? "Light it" : p->power < 0 ? "Turn on" : 0;
    if (turn && ui_button((rect){ x, y + 4, 120, 30 }, turn, 1)) app_cmd(CMD_TOGGLE_DEVICE, dev, 0, 0);
    if (burner && !fuel) ui_text(x + (turn ? 134 : 0), y + 9, 15, C_TEXT, LEFT, p->heat > 0 || p->light_radius > 0 ? "Put wood or coal in, it lights by itself" : "Put fuel in, it burns while it works");
    if (turn || (burner && !fuel)) y += 46;
    if (d->container != NONE16 && me()->open_container < MAX_CONTAINERS) {
        const container *k = &s->containers[me()->open_container];
        ui_text(x, y, 15, C_DIM, LEFT, "Inside. Shift-click moves items over.");
        y += 24;
        for (int i = 0; i < k->slots; i++) slot_draw(s, (rect){ x + (float)(i % 6) * 58, y + (float)(i / 6) * 58, 54, 54 }, 200 + (u32)i, 0);
        y += (float)((k->slots + 5) / 6) * 58 + 8;
        ui_text(x, y, 15, C_DIM, LEFT, "Bag");
        y += 24;
        for (int i = 0; i < BAG_SLOTS; i++) slot_draw(s, (rect){ x + (float)(i % 10) * 35, y + (float)(i / 10) * 35, 33, 33 }, (u32)i, 0);
        y += 4 * 35 + 12;
    }
    queue_draw(s, x, y, w, dev);
}

/* What there is material for, worked out a few times a second: with full chests around it is a lot to ask in every frame */
static const u8 *possible(const sim *s, u32 dev) {
    static u8 can[MAX_RECIPES];
    static const sim *of; static u32 where; static float at;
    if (of == s && where == dev && g.time >= at && g.time < at + 0.2f) return can;
    of = s; where = dev; at = g.time;
    const char *why;
    for (int i = 0; i < s->c->recipe_count; i++) can[i] = (u8)recipe_can(s, g.me, i, dev, chests_around(s), &why);
    return can;
}

/* What could go in for one ingredient: stacks of the bag, then kinds of things in the chests. A wish says which (sim.h) */
typedef struct choice { u16 wish; u32 stored; const item_stack *st; } choice;
static int choices(const sim *s, const ingredient *q, choice *out, int max) {
    const stock_list *const k = chests_around(s);
    int kinds = 0, n = 0, all = 0;
    choice in[16];
    for (int i = 0; i < k->kinds; i++) {
        const item_stack *const st = &k->kind[i].like;
        if (!ingredient_matches(s->c, q, st)) continue;
        const u16 wish = stock_wish(st);
        int j = 0;
        while (j < kinds && in[j].wish != wish) j++;
        if (j == (int)COUNT(in)) continue;
        if (j == kinds) in[kinds++] = (choice){ .wish = wish, .st = st };
        in[j].stored += k->kind[i].count;
    }
    for (int b = 0; b < BAG_SLOTS; b++) all += !stack_empty(&me()->bag[b]) && ingredient_matches(s->c, q, &me()->bag[b]);
    const int space = all + kinds > max ? maxi(max - mini(kinds, max / 2), 0) : all;      /* neither crowds the other out */
    for (int b = 0; b < BAG_SLOTS && n < space; b++) if (!stack_empty(&me()->bag[b]) && ingredient_matches(s->c, q, &me()->bag[b])) out[n++] = (choice){ .wish = (u16)b, .st = &me()->bag[b] };
    for (int j = 0; j < kinds && n < max; j++) out[n++] = in[j];
    return n;
}
static int still_there(const sim *s, const ingredient *q, u16 wish) {
    if (wish < BAG_SLOTS) return !stack_empty(&me()->bag[wish]) && ingredient_matches(s->c, q, &me()->bag[wish]);
    const stock_list *const k = chests_around(s);
    for (int i = 0; i < k->kinds; i++) if (stock_wish(&k->kind[i].like) == wish) return ingredient_matches(s->c, q, &k->kind[i].like);
    return 0;
}

/* Which of its ingredients has that in its name, + 1 */
static int uses_text(const content *c, const recipe_def *q, const char *needle) {
    char name[128];
    for (int i = 0; i < q->input_count; i++) { ingredient_name(c, &q->inputs[i], name, sizeof name); if (has_text(name, needle)) return i + 1; }
    return 0;
}

void craft_draw(sim *s, rect r) {
    const content *c = s->c;
    const u32 dev = me()->open_device < MAX_DEVICES && s->devices[me()->open_device].used && s->devices[me()->open_device].kind == DEVICE_STATION
        && c->pieces[s->pieces[s->devices[me()->open_device].piece].def].station != STATION_RESEARCH ? me()->open_device : NONE32;      /* nothing is made at a research table */
    const piece_def *bench = dev == NONE32 ? 0 : &c->pieces[s->pieces[s->devices[dev].piece].def];
    static u32 last_dev = NONE32;
    if (last_dev != dev) { last_dev = dev; tab = -1; scroll = 0; craft_select(-1); craft_closed(); }
    const u32 lacks = bench ? station_lacks(s, dev) : 0;
    /* Categories by what comes out */
    static const char *const tabs[] = { "All", "Materials", "Components", "Parts", "Tools", "Weapons", "Clothes", "Supplies", "Ammo" };
    const float left = 430, x = r.x + 20;
    float y = r.y + 14;
    for (int i = 0; i < 9; i++) if (ui_tab((rect){ x + (float)(i % 5) * 84, y + (float)(i / 5) * 30, 82, 28 }, tabs[i], tab == i - 1)) { tab = i - 1; scroll = 0; }
    y += 68;
    ui_field((rect){ x, y, left - 160, 30 }, filter, sizeof filter, &filter_focus, "Search");
    ui_check((rect){ x + left - 148, y, 148, 30 }, "Only possible", &only_possible);
    y += 40;
    const rect list = { x, y, left, r.y + r.h - y - 16 };
    static int shown[MAX_RECIPES];
    /* First what is made here, by its name and then by what goes into it. Whoever looks for something by name also learns where else it is made */
    static u8 used[MAX_RECIPES];                                /* found by an ingredient: which, + 1 */
    const u8 *const can_be = only_possible ? possible(s, dev) : 0;
    int n = 0, here = 0;
    for (int i = 0, pass = 0; i < c->recipe_count || pass < (!filter[0] ? 0 : only_possible ? 1 : 3); i++) {
        if (i == c->recipe_count) { i = 0; pass++; }
        const int away = pass > 1;
        const recipe_def *q = &c->recipes[i];
        const int known = recipe_known(s, g.me, i);
        if ((known && (bench ? q->station == bench->station || (q->station == STATION_HAND && recipe_place(s, i, dev) == dev) : q->station == STATION_HAND)) == away) continue;
        if (tab >= 0 && c->items[q->outputs[0].item].kind != tab) continue;
        const int named = has_text(q->name, filter), part = named ? 0 : uses_text(c, q, filter);
        if (pass & 1 ? !part : !named) continue;
        if (can_be && !can_be[i]) continue;
        used[n] = (u8)part;
        shown[n++] = i;
        if (!away) here = n;
    }
    float ly = ui_scroll(list, &scroll, (float)n * 46);
    for (int i = 0; i < n; i++, ly += 46) {
        if (ly > list.y + list.h || ly < list.y - 46) continue;
        const recipe_def *q = &c->recipes[shown[i]];
        const char *why = "";
        const u32 at = recipe_place(s, shown[i], dev);
        const int can = recipe_can(s, g.me, shown[i], at, chests_around(s), &why);
        char where[128];
        if (i >= here) { recipe_where(s, shown[i], where, sizeof where); why = where; }
        const rect row = { x, ly, left - 12, 42 };
        const int h = ui_hover(row);
        ui_box(row, recipe == shown[i] ? RGBA(82, 58, 34, 235) : h ? C_HOVER : C_SLOT, 4);
        ui_model_icon((rect){ x + 5, ly + 2, 38, 38 }, c->items[q->outputs[0].item].model, can ? 0xffffffff : 0x90a0a0a0);
        ui_textf(x + 52, ly + 4, 17, can ? C_TEXT : C_DIM, LEFT, q->outputs[0].count > 1 ? "%s x%u" : "%s", q->name, q->outputs[0].count);
        const char *const waits = can && at != NONE32 ? recipe_waits(q, bench, lacks) : 0;
        const char *state = waits ? waits : can ? i < here ? "ready" : "ready, by hand" : why;
        char with[224];
        if (used[i]) {
            char name[96];
            ingredient_name(c, &q->inputs[used[i] - 1], name, sizeof name);
            snprintf(with, sizeof with, "Uses %s. %c%s", name, state[0] & ~32, state + 1);
            state = with;
        }
        ui_fit(x + 52, ly + 23, left - 80, 14, waits ? C_ACCENT : can ? C_GOOD : C_DIM, state);
        if (h && ui.pressed & 1) { craft_select(shown[i]); ui_beep(1); }
    }
    ui_scroll_end();
    if (!n) ui_wrap(x, list.y + 10, left - 20, 16, C_DIM, bench && !filter[0] && tab < 0 && !only_possible ? "Nothing known for this station yet. Research more, or look for blueprints." : "Nothing matches.");

    /* The chosen recipe */
    const float mx = x + left + 26, mw = r.w - left - 26 - 400;
    if (recipe >= 0 && recipe < c->recipe_count) {
        const recipe_def *q = &c->recipes[recipe];
        const u32 at = recipe_place(s, recipe, dev);
        const item_def *out = &c->items[q->outputs[0].item];
        const rect icon = { mx, r.y + 20, 120, 120 };
        ui_box(icon, C_SLOT, 5);
        ui_model_icon(icon, out->model, 0xffffffff);
        ui_head(mx + 136, r.y + 14, 34, 0.02f, C_TEXT, LEFT, q->name);
        ui_wrap(mx + 136, r.y + 54, mw - 140, 15, C_DIM, out->desc);
        char line[160];
        size_t k = (size_t)snprintf(line, sizeof line, "%.0f s", (double)q->seconds);
        if (q->temperature > 0) k += (size_t)snprintf(line + k, sizeof line - k, ",  %.0f\u00b0C", (double)q->temperature);
        if (q->power > 0) k += (size_t)snprintf(line + k, sizeof line - k, ",  %.0f W", (double)q->power);
        if (q->station_tier) k += (size_t)snprintf(line + k, sizeof line - k, ",  %s tier %u", station_text(q->station), q->station_tier);
        snprintf(line + k, sizeof line - k, ",  %s %.0f", skill_names[q->skill], (double)me()->skill[q->skill]);
        ui_text(mx, r.y + 150, 15, C_DIM, LEFT, line);
        float iy = r.y + 180;
        ui_text(mx, iy, 17, C_DIM, LEFT, q->assembles ? "Parts, they stay on the weapon" : "Needs");
        iy += 26;
        for (int i = 0; i < q->input_count; i++, iy += 58) {
            const ingredient *g_ = &q->inputs[i];
            const int own = ingredient_have(s, g.me, recipe, g_, at, chests_around(s)), need = g_->count * many;
            char name[128];
            ingredient_name(c, g_, name, sizeof name);
            const rect row = { mx, iy, mw, 52 };
            ui_box(row, C_SLOT, 4);
            ui_text(mx + 12, iy + 6, 16, own >= need ? C_TEXT : C_BAD, LEFT, name);
            char from[160] = "", count[48], line2[272];
            if (own < need) whence(s, g_, from, sizeof from);
            have_text(count, sizeof count, own, need, ingredient_stored(c, g_, chests_around(s)));
            snprintf(line2, sizeof line2, "%s%s%s", count, g_->role == 1 ? ",  sets the material" : "", from);
            choice pick_of[24];
            const int stacks = choices(s, g_, pick_of, clampi((int)((mw - 306) / 46), 0, COUNT(pick_of)));
            ui_fit(mx + 12, iy + 28, maxf(mw - 36 - 46 * (float)stacks, 284), 13, C_DIM, line2);
            /* Which stack to use, best first by default */
            for (int b = 0; b < stacks; b++) {
                const rect pick = { mx + mw - 6 - 46 * (float)(stacks - b), iy + 4, 44, 44 };
                const u16 wish = pick_of[b].wish;
                const u32 stored = pick_of[b].stored;
                item_stack like = *pick_of[b].st;
                if (stored) like.count = (u16)mini((int)stored, 0xffff);
                const item_stack *const st = &like;
                ui_box(pick, chosen[i] == wish ? RGBA(92, 66, 38, 255) : C_PANEL2, 4);
                stack_icon(s, pick, st);
                if (stored) ui_text(pick.x + 4, pick.y + 1, 11, C_ACCENT, LEFT, "chest");
                ui_border(pick, chosen[i] == wish ? C_ACCENT : C_LINE, 4, 1);
                if (!ui_hover(pick)) continue;
                if (stored) {
                    char title[96], text[128];
                    snprintf(title, sizeof title, st->material != 0xff && c->items[st->item].material == 0xff ? "%s (%s)" : "%s", c->items[st->item].name, st->material != 0xff ? c->materials[st->material].name : "");
                    snprintf(text, sizeof text, "%u in the chests around. The nearest chest is emptied first.", stored);
                    ui_tooltip(title, C_TEXT, text);
                } else item_tooltip(s, st);
                if (ui.pressed & 1) { chosen[i] = chosen[i] == wish ? NONE16 : wish; ui_beep(1); }
            }
        }
        for (int i = 0; i < 6; i++) if (chosen[i] != NONE16 && (i >= q->input_count || !still_there(s, &q->inputs[i], chosen[i]))) chosen[i] = NONE16;
        item_stack made;
        iy += 6;
        if (recipe_preview(s, g.me, recipe, chosen, at, chests_around(s), &made)) {
            const rect pr = { mx, iy, mw, 54 };
            ui_box(pr, C_PANEL2, 4);
            stack_icon(s, (rect){ mx + 4, iy + 3, 48, 48 }, &made);
            ui_textf(mx + 62, iy + 7, 16, quality_color(made.quality), LEFT, "Quality %u%s%s", made.quality, made.material != 0xff ? ", " : "", made.material != 0xff ? c->materials[made.material].name : "");
            ui_text(mx + 62, iy + 29, 13, C_DIM, LEFT, "Hover to see what you would get");
            if (ui_hover(pr)) item_tooltip(s, &made);
            iy += 64;
        }
        const char *why = "";
        const int can = recipe_can(s, g.me, recipe, at, chests_around(s), &why), known = recipe_known(s, g.me, recipe);
        /* No more than there is material for */
        static int most = 1, most_of = -1; static float most_at;
        if (most_of != recipe || g.time < most_at || g.time >= most_at + 0.2f) { most_of = recipe; most_at = g.time; most = recipe_most(s, g.me, recipe, chosen, at, chests_around(s), 50); }
        many = clampi(many, 1, maxi(most, 1));
        ui_textf(mx, iy + 8, 17, C_TEXT, LEFT, "x%d", many);
        float f = (float)many;
        if (most > 1 && ui_slider((rect){ mx + 50, iy + 4, mw - 350, 28 }, &f, 1, (float)most)) many = clampi((int)roundf(f), 1, most);
        if (can && most > 0) ui_textf(most > 1 ? mx + mw - 194 : mx + 50, iy + 9, 15, C_DIM, most > 1 ? RIGHT : LEFT, most > 1 ? "of %d" : "Material for %d", most);
        if (ui_button((rect){ mx + mw - 180, iy, 180, 38 }, "Craft", can)) {
            sim_cmd cmd = { .kind = CMD_CRAFT, .a = (u32)recipe, .n = (u32)many, .b = at };
            memcpy(cmd.slots, chosen, sizeof chosen);
            app_command(&cmd);
        }
        const char *const waits = can && at != NONE32 ? recipe_waits(q, bench, lacks) : 0;
        char where[128];
        if (!known || (!can && q->station != STATION_HAND && (!bench || bench->station != q->station))) { recipe_where(s, recipe, where, sizeof where); why = where; }
        if (!can) ui_text(mx + mw, iy + 44, 15, C_BAD, RIGHT, why);
        else if (waits) ui_textf(mx + mw, iy + 44, 15, C_ACCENT, RIGHT, "It will wait: %c%s", waits[0] | 32, waits + 1);
    } else ui_wrap(mx, r.y + 30, mw, 17, C_DIM, "Pick a recipe. Many ask for a kind of material, not one item: harder metal makes better blades, springy wood better bows. Quality comes from the materials, the station and your skill.\n\nWhat lies in the chests of your base counts too, as far as 40 m around you: after the bag, the nearest chest first.");

    const float qx = r.x + r.w - 372;
    (void)side_scroll;
    if (dev == NONE32) queue_draw(s, qx, r.y + 18, 352, NONE32); else station_state(s, qx, r.y + 16, 352, dev);
    slots_end(s);
}
