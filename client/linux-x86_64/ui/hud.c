#include "ui/online.h"
#include "world/caves.h"
#include "ui/crew.h"
#include "ui/screens.h"
#include <stdio.h>

typedef struct note { char text[120]; color c; float age; int item, count; } note;
static note notes[10]; static int note_count;
static float hit_mark, kill_mark, banner_t; static char banner[80], banner_sub[120];
static float place_seen[MAX_POIS];
static int hint_step, raid_told, full_told; static u32 full_item = NONE32; static float full_in;
typedef struct mark { u32 node; vec3 at; float dist, shown; u8 free; } mark;
static mark marks[16]; static int mark_count; static float mark_at;

void hud_reset(void) { note_count = 0; hit_mark = kill_mark = banner_t = 0; memset(place_seen, 0, sizeof place_seen); hint_step = mark_count = raid_told = 0; mark_at = 0; harm_reset(); lessons_enter(0); }

static note *note_add(color c) {
    if (note_count == (int)COUNT(notes)) { memmove(notes, notes + 1, sizeof notes - sizeof *notes); note_count--; }
    note *n = &notes[note_count++];
    *n = (note){ .c = c, .item = -1 };
    return n;
}
void hud_note(color c, const char *fmt, ...) {
    va_list v;
    va_start(v, fmt);
    vsnprintf(note_add(c)->text, sizeof notes->text, fmt, v);
    va_end(v);
}
static void show_banner(const char *title, const char *sub) {
    snprintf(banner, sizeof banner, "%s", title);
    snprintf(banner_sub, sizeof banner_sub, "%s", sub);
    banner_t = 5;
}

/* A tool that found no room in the hotbar is out of sight: said once. Looked at a moment later, when it lies where it stays */
static void full_check(const content *c, u32 item) {
    if (full_told || set.hints <= 0 || item >= (u32)c->item_count || (c->items[item].kind != ITEM_TOOL && c->items[item].kind != ITEM_WEAPON)) return;
    full_item = item; full_in = 0.4f;
}
static void full_frame(const sim *s) {
    if (full_item == NONE32 || (full_in -= ui.dt) > 0) return;
    int in_bag = 0;
    for (int i = 0; i < BAG_SLOTS; i++) {
        const item_stack *const st = &me()->bag[i];
        if (i < HOTBAR && (stack_empty(st) || st->item == full_item)) { full_item = NONE32; return; }
        in_bag |= !stack_empty(st) && st->item == full_item;
    }
    if (in_bag) { hud_note(C_ACCENT, "Hotbar full: drag the %c%s there in the inventory (Tab)", s->c->items[full_item].name[0] | 32, s->c->items[full_item].name + 1); full_told = 1; }
    full_item = NONE32;
}

void hud_event(sim *s, const sim_event *e) {
    const content *c = s->c;
    harm_event(s, e);
    switch ((event_kind)e->kind) {
    case EV_MESSAGE:
        for (int i = 0; i < note_count; i++) if (notes[i].item < 0 && !strcmp(notes[i].text, e->text)) { notes[i].age = minf(notes[i].age, 0.2f); return; }      /* said already: it stays */
        hud_note(C_TEXT, "%s", e->text); audio_play(audio_sound("message"), BUS_UI, 0.4f, 1); break;
    case EV_PICKUP:
        full_check(c, e->id);
        for (int i = 0; i < note_count; i++) if (notes[i].item == e->id && notes[i].age < 3) { notes[i].count += (int)e->value; notes[i].age = 0; return; }
        { note *n = note_add(C_TEXT); n->item = e->id; n->count = (int)e->value; }
        break;
    case EV_CRAFTED: if (e->value > 0) {
            if (e->index == NONE32) full_check(c, e->id);
            const u32 at = e->index < MAX_DEVICES && s->devices[e->index].used ? s->devices[e->index].piece : NONE32;      /* made at a station it stays there */
            if (at < MAX_PIECES && s->pieces[at].used) hud_note(C_GOOD, "Made %s x%d. It lies in the %c%s", c->items[e->id].name, (int)e->value, c->pieces[s->pieces[at].def].name[0] | 32, c->pieces[s->pieces[at].def].name + 1);
            else hud_note(C_GOOD, "Made %s x%d", c->items[e->id].name, (int)e->value);
        }
        break;
    case EV_CRAFT_FAILED: hud_note(C_BAD, "%s", e->text[0] ? e->text : "Can't craft that"); break;
    case EV_RESEARCHED: show_banner(c->research[e->id].name, "Research complete"); break;
    case EV_SKILL_UP: hud_note(C_COLD, "%s skill is now %d", skill_names[e->id], (int)e->value); break;
    case EV_ITEM_BROKE: hud_note(C_BAD, "%s broke", c->items[e->id].name); break;
    case EV_CREW: crew_event(s, e); break;
    case EV_LOCK: if (e->who == g.me) crew_event(s, e); break;
    case EV_HIT_CREATURE: if (e->who == g.me) hit_mark = 0.25f; break;
    case EV_CREATURE_DIED: if (e->value > 0 && e->who == g.me) kill_mark = 0.6f; break;
    case EV_RAID_START: { char waves[40]; snprintf(waves, sizeof waves, e->id > 1 ? "Up to %d waves" : "They come in one wave", e->id); show_banner("The raiders are here", waves); break; }
    case EV_RAID_END: show_banner(e->value > 0 ? "Raid repelled" : "The raiders left", ""); break;
    case EV_WEATHER: if (e->id != WEATHER_CLEAR && e->id != WEATHER_OVERCAST) hud_note(C_ACCENT, "%s coming in", weather_names[e->id]); break;
    default: break;
    }
}

/* Held in the hand, the resource scanner puts the nearest ores and wrecks on the compass */
typedef struct scan_mark { u32 node; float dist; } scan_mark;
static scan_mark scan_marks[12]; static int scan_count; static float scan_at;

static void scan_update(const sim *s) {
    const item_stack *const h = &me()->bag[me()->hotbar];
    if (stack_empty(h) || strcmp(s->c->items[h->item].id, "scanner")) { scan_count = 0; scan_at = 0; return; }
    if (scan_at > 0 && g.time >= scan_at && g.time < scan_at + 0.4f) return;      /* tens of thousands of nodes: twice a second is enough */
    scan_at = g.time;
    scan_count = 0;
    item_stats st;
    stack_stats(s->c, h, &st);
    const vec3 p = me()->body.pos;
    for (int i = 0; i < s->layout->node_count; i++) {
        const node_spawn *const n = &s->layout->nodes[i];
        if (!s->c->nodes[n->type].scan || s->nodes[i].gone) continue;
        const float dist = hypotf(n->pos.x - p.x, n->pos.z - p.z);
        if (dist > st.v[STAT_range]) continue;
        int at = scan_count < (int)COUNT(scan_marks) ? scan_count++ : scan_count;
        while (at > 0 && scan_marks[at - 1].dist > dist) { if (at < (int)COUNT(scan_marks)) scan_marks[at] = scan_marks[at - 1]; at--; }
        if (at < (int)COUNT(scan_marks)) scan_marks[at] = (scan_mark){ (u32)i, dist };
    }
}

static float compass_x(vec3 from, vec3 to, float cx) {
    const float d = fmodf(atan2f(from.x - to.x, from.z - to.z) - g.yaw + 21 * PI_F, 2 * PI_F) - PI_F;
    return cx - d * 260;
}

static void compass(const sim *s) {
    const float cx = ui.w * 0.5f, y = 26, half = 330;
    ui_gradient((rect){ cx - half - 20, y - 8, 2 * half + 40, 34 }, RGBA(10, 12, 13, 120), RGBA(10, 12, 13, 60), 6);
    ui_clip((rect){ cx - half, 0, half * 2, 80 });
    static const char *const names[] = { "N", "NW", "W", "SW", "S", "SE", "E", "NE" };
    for (int i = 0; i < 24; i++) {
        float d = (float)i * PI_F / 12 - g.yaw;
        d = fmodf(d + 21 * PI_F, 2 * PI_F) - PI_F;
        const float x = cx - d * 260;
        if (fabsf(x - cx) > half) continue;
        const float a = 1 - fabsf(x - cx) / half;
        if (i % 3 == 0) ui_text(x, y - 4, i % 6 == 0 ? 20 : 15, fade(i == 0 ? C_ACCENT : C_TEXT, a), CENTER, names[i / 3]);
        else ui_box((rect){ x - 1, y + 4, 2, 7 }, fade(C_DIM, a * 0.7f), 0);
    }
    const vec3 p = me()->body.pos;
    float best = 40; char label[64] = ""; float label_x = 0; color label_c = 0;
    for (int i = -1; i < s->layout->poi_count; i++) {
        const vec3 at = i < 0 ? me()->spawn : s->layout->pois[i].pos;
        const float dist = sqrtf((at.x - p.x) * (at.x - p.x) + (at.z - p.z) * (at.z - p.z));
        if (i == 0 || dist < 12 || (i >= 2 && dist > 700)) continue;
        const float x = compass_x(p, at, cx);
        if (fabsf(x - cx) > half) continue;
        const color k = i < 0 ? C_GOOD : i == 1 ? C_FROST : C_ACCENT;
        ui_box((rect){ x - 4, y + 19, 8, 8 }, k, i < 0 ? 4 : 1);
        if (fabsf(x - cx) >= best) continue;                   /* one name, the one closest to the middle */
        best = fabsf(x - cx); label_x = x; label_c = k;
        snprintf(label, sizeof label, "%s %.0f m", i < 0 ? me()->bed_piece != NONE32 ? "Bed" : "Camp" : poi_name((world_map)s->ground->map, (poi_kind)s->layout->pois[i].kind), (double)dist);
    }
    scan_update(s);
    for (int i = scan_count - 1; i >= 0; i--) {
        const node_spawn *const n = &s->layout->nodes[scan_marks[i].node];
        const float x = compass_x(p, n->pos, cx), off = fabsf(x - cx);
        if (off > half) continue;
        ui_box((rect){ x - 3, y + 20, 6, 6 }, C_TEXT, 3);
        if (off >= best) continue;
        best = off; label_x = x; label_c = C_TEXT;
        snprintf(label, sizeof label, "%s %.0f m", s->c->nodes[n->type].name, (double)scan_marks[i].dist);
    }
    online_compass(p, cx, y, half, &best, label, sizeof label, &label_x, &label_c);
    /* One's own things are never out of sight: at the end of the strip when they lie behind, and always with the distance */
    vec3 fell[6];
    const int graves = grave_marks(fell, COUNT(fell));
    float from_x = 0, to_x = 0;
    for (int i = graves - 1; i >= 0; i--) {
        const float dist = hypotf(fell[i].x - p.x, fell[i].z - p.z), true_x = compass_x(p, fell[i], cx);
        const float x = clampf(true_x, cx - half + 8, cx + half - 8);
        if (true_x != x && i) continue;
        ui_box((rect){ x - 6, y + 17, 12, 12 }, RGBA(0, 0, 0, 170), 6);
        ui_box((rect){ x - 4.5f, y + 18.5f, 9, 9 }, C_LOST, 4.5f);
        if (i) continue;                                       /* the last death has its name there */
        char text[48];
        snprintf(text, sizeof text, "Your things %.0f m", (double)dist);
        const float w = ui_width(text, 14), left = clampf(x - w * 0.5f, cx - half, cx + half - w);
        ui_text(left, y + 30, 14, C_LOST, LEFT, text);
        from_x = left - 8; to_x = left + w + 8;
    }
    const float lw = ui_width(label, 14) * 0.5f;
    if (label[0] && (to_x <= from_x || label_x + lw < from_x || label_x - lw > to_x)) ui_text(label_x, y + 30, 14, label_c, CENTER, label);
    ui_unclip();
}

static void vitals(void) {
    const survival *l = &me()->life;
    const float x = 34, y = ui.h - 150;
    const struct { const char *name; float v; color c; } bars[] = {
        { "Health", l->health, RGBA(196, 76, 60, 255) }, { "Stamina", l->stamina, RGBA(206, 180, 84, 255) },
        { "Food", l->food, RGBA(176, 126, 70, 255) }, { "Water", l->water, RGBA(84, 150, 186, 255) } };
    for (int i = 0; i < 4; i++) {
        const float w = i == 0 ? 280 : 220, h = i == 0 ? 16 : 10, by = y + (i == 0 ? 0 : 10 + 24 * (float)i);
        const int low = bars[i].v < 22;
        const float pulse = low ? 0.6f + 0.4f * sinf(g.time * 7) : 1;
        ui_bar((rect){ x, by, w, h }, bars[i].v / 100, fade(bars[i].c, pulse));
        ui_textf(x + w + 10, by - 4, i == 0 ? 20 : 15, low ? C_BAD : C_TEXT, LEFT, "%.0f", (double)bars[i].v);
        if (i) ui_text(x + w + 42, by - 3, 14, C_TEXT, LEFT, bars[i].name);
    }
    /* Afflictions stack upwards above the bars */
    float ty = y - 34;
    #define STATE(cond, c, ...) if (cond) { char t[64]; snprintf(t, sizeof t, __VA_ARGS__); const float w = ui_width(t, 16) + 22; ui_box((rect){ x, ty, w, 24 }, RGBA(14, 16, 17, 190), 4); ui_box((rect){ x, ty, 4, 24 }, c, 2); ui_text(x + 13, ty + 2, 16, c, LEFT, t); ty -= 28; }
    STATE(l->bleeding > 0, C_BAD, "Bleeding %.0f", (double)l->bleeding)
    STATE(l->fracture, C_BAD, "Broken leg")
    STATE(l->infection > 1, C_BAD, "Infection %.0f", (double)l->infection)
    STATE(l->toxicity > 4, RGBA(150, 190, 70, 255), "Toxins %.0f", (double)l->toxicity)
    STATE(l->radiation > 4, RGBA(196, 210, 70, 255), "Radiation %.0f", (double)l->radiation)
    STATE(l->wetness > 25, C_COLD, "Wet %.0f", (double)l->wetness)
    STATE(l->body_temp < 35.6f, C_COLD, "Freezing %.1f\u00b0", (double)l->body_temp)
    STATE(l->body_temp > 38.4f, C_ACCENT, "Overheating %.1f\u00b0", (double)l->body_temp)
    STATE(me()->carry_weight > me()->carry_max, C_ACCENT, "Overloaded %.0f/%.0f kg", (double)me()->carry_weight, (double)me()->carry_max)
    STATE(l->food <= 25, l->food > 0 ? C_ACCENT : C_BAD, l->food > 0 ? "Hungry" : "Starving")
    STATE(l->water <= 25, l->water > 0 ? C_ACCENT : C_BAD, l->water > 0 ? "Thirsty" : "Dying of thirst")
    STATE(l->sheltered, C_GOOD, "Sheltered")
    STATE(g.run.on, C_ACCENT, g.run.walk ? "Auto run: walking" : g.run.winded ? "Auto run: catching breath" : "Auto run")
    #undef STATE
}

static void clock_box(const sim *s) {
    const float x = ui.w - 34;
    const float f = day_fraction(s->time);
    const int minutes = (int)(f * 1440);
    ui_textf(x, 24, 30, C_TEXT, RIGHT, "%02d:%02d", minutes / 60, minutes % 60);
    ui_textf(x, 60, 16, C_TEXT, RIGHT, "Day %d, %s", day_index(s->time) + 1, season_name((world_map)s->weather.map, (season)s->weather.season));
    ui_textf(x, 82, 16, C_TEXT, RIGHT, "%s, %.0f\u00b0", weather_names[s->weather.kind], (double)me()->life.air_temp);
    ui_textf(x, 104, 16, C_FROST, RIGHT, "%u insight", me()->insight);
}

static void hotbar(sim *s) {
    const float size = 62, gap = 6, w = HOTBAR * (size + gap) - gap, x = (ui.w - w) * 0.5f, y = ui.h - size - 24;
    for (int i = 0; i < HOTBAR; i++) {
        const rect r = { x + (float)i * (size + gap), y, size, size };
        const item_stack *st = &me()->bag[i];
        ui_box(r, RGBA(20, 22, 24, 170), 4);
        if (!stack_empty(st)) stack_icon(s, r, st);
        ui_border(r, i == me()->hotbar ? C_ACCENT : RGBA(90, 94, 92, 110), 4, i == me()->hotbar ? 2 : 1);
        ui_textf(r.x + 5, r.y + 2, 13, C_DIM, LEFT, "%d", i + 1);
    }
    const item_stack *h = &me()->bag[me()->hotbar];
    if (stack_empty(h)) return;
    const item_def *d = &s->c->items[h->item];
    ui_text(ui.w * 0.5f, y - 28, 17, fade(quality_color(h->quality), 0.9f), CENTER, d->name);
    if (d->attack == ATTACK_GUN || d->attack == ATTACK_BEAM || d->attack == ATTACK_BOW || (d->attack == ATTACK_THROW && d->ammo != NONE16)) {
        item_stats st;
        stack_stats(s->c, h, &st);
        const float ax = ui.w - 34, ay = ui.h - 86;
        const int left = d->ammo != NONE16 ? slots_count(me()->bag, BAG_SLOTS, d->ammo) : 0;
        const int nocked = d->attack == ATTACK_BOW && st.v[STAT_reload] <= 0;      /* no magazine: every shot comes from the bag (combat.c) */
        if (nocked) { ui_textf(ax, ay, 40, left ? C_TEXT : C_BAD, RIGHT, "%d", left); ui_text(ax, ay + 44, 18, C_TEXT, RIGHT, d->ammo != NONE16 ? s->c->items[d->ammo].name : ""); return; }
        ui_textf(ax, ay, 40, h->charge ? C_TEXT : C_BAD, RIGHT, "%u", h->charge);
        if (d->ammo != NONE16) ui_textf(ax, ay + 44, 18, C_TEXT, RIGHT, "%s %d", s->c->items[d->ammo].name, left);
        else ui_text(ax, ay + 44, 18, C_TEXT, RIGHT, "charge");
        if (me()->reload > 0) ui_arc(ui.w * 0.5f, ui.h * 0.5f, 24, 4, 0, 1 - me()->reload / maxf(st.v[STAT_reload], 0.1f), C_TEXT);
    }
}

/* What E and a click do, by the rules of the sim that carry it out: nothing is promised that does not happen */
static const char *node_prompt(sim *s, const sim_target *t) {
    static char need[64];
    static const char *const tools[TOOL_KIND_COUNT] = { "axe", "pickaxe", "knife", "shovel", "hammer", "wire cutter" };
    const node_def *const d = &s->c->nodes[s->layout->nodes[t->index].type];
    if (d->pickup) return "E  Take";
    item_stats tool;
    sim_target meets;
    const int strikes = blow_look(s, g.me, &tool, &meets);
    const item_stack *const h = &me()->bag[me()->hotbar];
    item_stats own = { 0 };
    if (!stack_empty(h)) stack_stats(s->c, h, &own);
    const int has = own.v[d->tool <= TOOL_HAMMER ? STAT_chop + d->tool : STAT_cut] > 0;      /* fists are no bad axe */
    float power = strikes ? tool.v[d->tool <= TOOL_HAMMER ? STAT_chop + d->tool : STAT_cut] : 0;
    if (strikes && d->min_power == 0) power = maxf(power, 0.3f);
    if (power <= 0 || power * 1.15f < d->min_power) {           /* the rule of node_hit */
        if (node_branches(s, t->index)) return "E  Break off a stick";
        snprintf(need, sizeof need, has ? "Needs a better %s" : *tools[d->tool] == 'a' ? "Needs an %s" : "Needs a %s", tools[d->tool]);
        return need;
    }
    if (meets.kind == BODY_NODE && meets.index == t->index) {
        if (has) return "Left click  Harvest";
        snprintf(need, sizeof need, "Left click  Harvest, slow without %s %s", *tools[d->tool] == 'a' ? "an" : "a", tools[d->tool]);
        return need;
    }
    return meets.kind == BODY_NONE ? "Go closer" : 0;           /* the eye sees further than a tool reaches */
}

static u32 door_in(const sim *s, const piece *frame) {
    u32 bodies[32];
    const int n = phys_sphere(s->phys, v3_add(frame->pos, v3(0, 1, 0)), 1.2f, BODY_BIT(BODY_PIECE), bodies, COUNT(bodies));
    for (int i = 0; i < n; i++) {
        const u32 k = phys_get(s->phys, bodies[i])->owner;
        if (s->c->pieces[s->pieces[k].def].shape == SHAPE_DOOR && v3_dist(s->pieces[k].pos, frame->pos) < 0.12f) return k;
    }
    return NONE32;
}

static const char *core_prompt(const sim *s) {
    static char text[80];
    if (s->climate_stage >= 5) return "The station is running";
    char id[24];
    snprintf(id, sizeof id, "climate_part_%d", s->climate_stage + 1);
    const int part = content_find_item(s->c, id);
    if (part < 0) return 0;
    snprintf(text, sizeof text, slots_count(me()->bag, BAG_SLOTS, part) ? "E  Fit the part: %s" : "Needs: %s", s->c->items[part].name);
    return text;
}

static const char *bed_prompt(const sim *s, u32 at) {
    const float day = day_fraction(s->time);
    const int light = day > 0.27f && day < 0.72f;               /* nobody sleeps then */
    const piece *const p = &s->pieces[at];
    const u32 user = p->device != NONE16 ? s->devices[p->device].user : 0;
    if (user && user - 1 != me()->person && p->owner != me()->person) return "Somebody else sleeps here";
    if (me()->bed_piece == at) return light ? "You wake up here. Sleep is for the night" : "E  Sleep";
    return light ? "E  Wake up here from now on" : "E  Sleep, and wake up here from now on";
}

static const char *piece_prompt(sim *s, u32 at, char *name, size_t size) {
    static char text[64];
    const piece *p = &s->pieces[at];
    if (!p->used) return 0;
    if (s->c->pieces[p->def].shape == SHAPE_DOORWAY) {          /* the frame works the door in it */
        const u32 door = door_in(s, p);
        if (door != NONE32) p = &s->pieces[at = door];
    }
    const piece_def *const d = &s->c->pieces[p->def];
    snprintf(name, size, "%s", d->name);
    if (piece_locked(s, at, text, sizeof text)) return text;
    const int seat = piece_is_seat(s->c, p->def);
    if (d->shape != SHAPE_DOOR && d->device == DEVICE_NONE && !d->slots && !seat) return 0;
    if (v3_dist(p->pos, v3_add(me()->body.pos, v3(0, 1, 0))) >= 5) return "Go closer";       /* near_player of player.c */
    if (d->shape == SHAPE_DOOR) return p->open ? "E  Close" : "E  Open";
    if (d->device == DEVICE_BED) return bed_prompt(s, at);
    if (d->device == DEVICE_CLIMATE_CORE) return core_prompt(s);
    if (d->device == DEVICE_STATION) return "E  Use";
    if (!d->slots && p->device != NONE16) {
        const device *const v = &s->devices[p->device];
        switch (d->device) {
        case DEVICE_SWITCH: case DEVICE_LIGHT: case DEVICE_HEATER: case DEVICE_COOLER: case DEVICE_AIR_FILTER: case DEVICE_ALARM: case DEVICE_SHIELD: return p->on ? "E  Turn off" : "E  Turn on";
        case DEVICE_BATTERY: snprintf(text, sizeof text, "%.0f of %.0f Wh stored", (double)v->stored, (double)d->power_store); return text;
        case DEVICE_TANK: case DEVICE_RAIN_COLLECTOR: case DEVICE_PURIFIER:       /* drink of build.c. Online nobody says how much is in it */
            if (!s->rules.online && v->water_stored < 0.05f) return "Empty";
            if (me()->life.water >= 99) snprintf(text, sizeof text, "You are not thirsty"); else snprintf(text, sizeof text, device_water_dirty(s, p->device) ? "E  Drink, probably unwise" : "E  Drink");
            if (!s->rules.online) snprintf(text + strlen(text), sizeof text - strlen(text), v->water_stored < 10 ? ".  %.1f of %.0f l" : ".  %.0f of %.0f l", (double)v->water_stored, (double)maxf(d->water_store, 20));
            return text;
        case DEVICE_SOLAR: case DEVICE_WIND: case DEVICE_PUMP: case DEVICE_TURRET: case DEVICE_CONVEYOR: return 0;      /* nothing to do by hand */
        default: break;
        }
    }
    if (d->device != DEVICE_NONE) return d->slots ? "E  Open" : 0;
    if (seat) return me()->doing == DOING_SIT ? "E  Get up" : "E  Sit down";
    return "E  Open";
}

static const char *loot_prompt(const sim *s, u32 at, char *name, size_t size) {
    const container *const k = &s->containers[at];
    if (k->kind == 2 && k->owner == NONE32) {                   /* what a dead player left: may_open of player.c */
        if (k->player == me()->person) { snprintf(name, size, "Your remains"); return grave_empty(s, at) ? "Empty" : "E  Take your things"; }
        const int known = k->player < MAX_PEOPLE && s->people[k->player].used;
        if (known) snprintf(name, size, "Remains of %s", person_name(s, k->player)); else snprintf(name, size, "Remains");
        return known && !s->rules.pvp ? "Not yours" : "E  Search";
    }
    if (k->kind == 2) snprintf(name, size, "Body");
    else if (at < (u32)s->layout->loot_count) {
        const char *const id = s->c->loot[s->layout->loot[at].table].id;
        snprintf(name, size, "%s", strncmp(id, "loot_", 5) ? id : id + 5);
    }
    if (name[0] >= 'a' && name[0] <= 'z') name[0] = (char)(name[0] - 32);
    for (char *q = name; *q; q++) if (*q == '_') *q = ' ';
    return k->looted && k->kind == 1 ? "E  Search again" : "E  Search";
}

static const char *prompt(sim *s, char *name, size_t size) {
    const sim_target *t = &me()->target;
    const content *c = s->c;
    name[0] = 0;
    switch (target_far(t) ? BODY_NONE : t->kind) {
    case BODY_NODE:
        snprintf(name, size, "%s", c->nodes[s->layout->nodes[t->index].type].name);
        return node_prompt(s, t);
    case BODY_PIECE: return piece_prompt(s, t->index, name, size);
    case BODY_LOOT: return loot_prompt(s, t->index, name, size);
    case BODY_DROP: {
        const drop *d = &s->drops[t->index];
        if (!d->used) return 0;
        snprintf(name, size, d->stack.count > 1 ? "%s x%u" : "%s", c->items[d->stack.item].name, d->stack.count);
        item_stack bag[BAG_SLOTS], st = d->stack;
        memcpy(bag, me()->bag, sizeof bag);
        slots_add(c, bag, BAG_SLOTS, &st);
        return st.count == d->stack.count ? "Your bag is full" : "E  Take"; }
    case BODY_CREATURE: {
        const creature *k = &s->creatures[t->index];
        snprintf(name, size, "%s", c->creatures[k->def].name);
        if (k->mode != CM_DEAD) return 0;
        for (int i = s->layout->loot_count; i < s->container_top; i++) if (s->containers[i].used && s->containers[i].kind == 2 && s->containers[i].owner == t->index) return "E  Search";
        return "Nothing on it"; }
    default: {
        const water_kind water = water_ahead(s, g.me, 0);
        if (water != WATER_FRESH) return water == WATER_SALT ? "Salt water" : 0;
        const int left = vessel_room(s, g.me);
        return left > 0 ? "E  Fill with water" : !left ? "Full" : "E  Drink, probably unwise"; }
    }
}

/* The view through a telescopic sight: tube, blurred rim and a fine reticle */
static void scope_view(float a) {
    const float cx = ui.w * 0.5f, cy = ui.h * 0.5f, r = ui.h * 0.44f, far = hypotf(cx, cy) + 20;
    ui_arc(cx, cy, far, far - r, 0, 1, fade(RGBA(3, 3, 4, 255), a));
    for (int i = 0; i < 12; i++) ui_arc(cx, cy, r + 1 - (float)i * 4, 5, 0, 1, fade(RGBA(3, 3, 4, (u32)(110 - i * 9)), a));
    const color line = fade(RGBA(6, 6, 8, 235), a);
    for (int i = 0; i < 4; i++) {
        const float x = i == 0 ? 1.0f : i == 1 ? -1.0f : 0, y = i == 2 ? 1.0f : i == 3 ? -1.0f : 0;
        ui_line(cx + x * 7, cy + y * 7, cx + x * r * 0.5f, cy + y * r * 0.5f, 1.4f, line);
        ui_line(cx + x * r * 0.5f, cy + y * r * 0.5f, cx + x * r, cy + y * r, 5, line);
        for (int k = 1; k < 5 && i != 3; k++) {
            const float d = r * 0.1f * (float)k, h = k % 2 ? 4 : 7;
            ui_line(cx + x * d - y * h, cy + y * d - x * h, cx + x * d + y * h, cy + y * d + x * h, 1.4f, line);
        }
    }
    ui_box((rect){ cx - 1.5f, cy - 1.5f, 3, 3 }, fade(RGBA(220, 40, 30, 255), a), 1.5f);
}

/* A tool swung past a tree or a rock that is near: branches and twigs hold no blow, and nothing said so */
static const char *miss_hint(sim *s) {
    enum { FAR = 6 };
    static char text[96]; static float left;
    left = maxf(0, left - ui.dt);
    if (me()->swing <= 0) return left > 0 ? text : 0;
    const item_stack *const h = &me()->bag[me()->hotbar];
    item_stats own = { 0 }, tool;
    sim_target meets;
    if (stack_empty(h)) return 0;
    stack_stats(s->c, h, &own);
    if ((own.v[STAT_chop] <= 0 && own.v[STAT_mine] <= 0) || !blow_look(s, g.me, &tool, &meets)) return 0;
    if (meets.kind != BODY_NONE) { left = 0; return 0; }
    u32 bodies[64];
    const vec3 ahead = look_dir(g.eye_yaw, 0);
    const node_def *near = 0;
    float least = FAR;
    for (int i = 0, n = phys_sphere(s->phys, g.eye, FAR, BODY_BIT(BODY_NODE), bodies, COUNT(bodies)); i < n; i++) {
        const u32 k = phys_get(s->phys, bodies[i])->owner;
        const node_def *const d = &s->c->nodes[s->layout->nodes[k].type];
        const float power = d->tool > TOOL_MINE ? 0 : own.v[STAT_chop + d->tool];
        const vec3 to = v3_sub(s->layout->nodes[k].pos, g.eye);
        const float dist = hypotf(to.x, to.z);
        if (d->pickup || power <= 0 || power * 1.15f < d->min_power || s->nodes[k].gone || dist >= least) continue;
        if (to.x * ahead.x + to.z * ahead.z < (dist > 1 ? 0.6f : 0.2f) * dist) continue;
        least = dist; near = d;
    }
    if (!near) { left = 0; return 0; }
    snprintf(text, sizeof text, least > tool.v[STAT_reach] + 0.3f ? "Go closer to the %s%c%s" : "Aim at the %s%c%s", near->tool == TOOL_CHOP ? "trunk of the " : "", near->name[0] | 32, near->name + 1);
    left = 3;
    return text;
}

static int on_screen(vec3 at, float *x, float *y);

static void crosshair(sim *s) {
    float cx = ui.w * 0.5f, cy = ui.h * 0.5f;
    if (me()->draw > 0) ui_arc(cx, cy, 16, 3, 0, me()->draw, C_ACCENT);
    if (me()->draw < 0) ui_arc(cx, cy, 16, 3, 0, -me()->draw, me()->draw <= -0.99f ? C_BAD : C_ACCENT);   /* beam heat */
    if (g.scope < 0.5f) {
        ui_box((rect){ cx - 2, cy - 2, 4, 4 }, RGBA(255, 255, 255, 190), 2);
        ui_border((rect){ cx - 3.5f, cy - 3.5f, 7, 7 }, RGBA(0, 0, 0, 110), 3.5f, 1);
    }
    if (hit_mark > 0 || kill_mark > 0) {
        const color c = kill_mark > 0 ? C_BAD : fade(C_TEXT, hit_mark * 4);
        for (int i = 0; i < 4; i++) { const float x = i & 1 ? 1.0f : -1.0f, y = i & 2 ? 1.0f : -1.0f; ui_line(cx + x * 8, cy + y * 8, cx + x * 15, cy + y * 15, 2, c); }
    }
    char name[96];
    const char *what = g.building ? 0 : prompt(s, name, sizeof name);
    if (g.building) return;
    if (!what && !name[0]) what = miss_hint(s);
    /* A body lies lower than the animal stood: what is said of it stands where it lies, or not at all */
    const creature *const body = me()->target.kind == BODY_CREATURE && s->creatures[me()->target.index].mode == CM_DEAD ? &s->creatures[me()->target.index] : 0;
    if (body) {
        float x, y;
        if (!on_screen(v3_add(body->body.pos, v3(0, 0.25f, 0)), &x, &y)) return;
        if (hypotf(x - cx, y - cy) > 110) { cx = x; cy = minf(y, ui.h - 250); }
    }
    char lock[64];
    const int own = piece_lock_hint(s, lock, sizeof lock) != 0;
    if (me()->target.kind == BODY_CREATURE && !what && foe_is(me()->target.index)) return;      /* named at the top, with its health */
    if (name[0] || what) {                             /* readable on snow and on wood */
        const float w = maxf(maxf(name[0] ? ui_width(name, 20) : 0, what ? ui_width(what, 16) : 0), own ? ui_width(lock, 16) : 0) + 24, top = name[0] ? 30 : 56;
        ui_box((rect){ cx - w * 0.5f, cy + top, w, (own ? 104 : what ? 82 : 60) - top }, RGBA(10, 12, 13, 170), 3);
    }
    const color faint = RGBA(196, 193, 182, 255);
    if (name[0]) ui_text(cx, cy + 34, 20, C_TEXT, CENTER, name);
    if (what) ui_text(cx, cy + 60, 16, faint, CENTER, what);
    if (own) ui_text(cx, cy + 82, 16, faint, CENTER, lock);
    /* Health of what is under the crosshair */
    float hp = -1;
    if (me()->target.kind == BODY_PIECE && !target_far(&me()->target) && s->pieces[me()->target.index].used) hp = s->pieces[me()->target.index].hp / s->c->pieces[s->pieces[me()->target.index].def].hp;
    if (me()->target.kind == BODY_CREATURE && s->creatures[me()->target.index].mode != CM_DEAD) hp = creature_health(s, me()->target.index);
    if (me()->target.kind == BODY_NODE) {
        const node_spawn *n = &s->layout->nodes[me()->target.index];
        if (!s->c->nodes[n->type].pickup) hp = s->nodes[me()->target.index].hp / maxf(s->c->nodes[n->type].hp * n->scale, 0.1f);
    }
    if (hp >= 0 && hp < 0.999f) ui_bar((rect){ cx - 60, cy + (own ? 110.0f : 88.0f), 120, 7 }, hp, C_BAD);
}

/* A line over the world, on something dark enough for any world behind it */
static void plated(float x, float y, float size, color c, const char *text) {
    const float w = ui_width(text, size) + 24;
    ui_box((rect){ x - w * 0.5f, y - 4, w, size + 11 }, RGBA(10, 12, 13, 215), 3);
    ui_text(x, y, size, c, CENTER, text);
}

static void build_help(sim *s) {
    const float cx = ui.w * 0.5f, y = ui.h - 200, status = y - 88;      /* above the hotbar. The status keeps clear of the piece in the middle */
    ui_box((rect){ cx - 400, y - 52, 800, 126 }, RGBA(10, 12, 13, 205), 5);
    static const char *const tools[] = { "Place", "Power line", "Water pipe", "Item belt", "Repair", "Upgrade", "Remove" };
    for (int i = 0; i < 7; i++) {
        const rect r = { cx - 385 + (float)i * 110, y - 44, 106, 28 };
        ui_box(r, (int)g.build_tool == i ? RGBA(92, 66, 38, 230) : RGBA(20, 22, 24, 190), 4);
        ui_text(r.x + 53, r.y + 5, 15, (int)g.build_tool == i ? C_TEXT : C_DIM, CENTER, tools[i]);
    }
    if (g.build_tool == BUILD_PLACE && g.build_def >= 0) {
        const piece_def *d = &s->c->pieces[g.build_def];
        ui_text(cx, y - 6, 20, C_TEXT, CENTER, d->name);
        cost_line(s, cx, y + 20, d->cost, d->cost_count, 15);
        char named[64];
        if (!g.ghost.ok) plated(cx, status, 20, RGBA(255, 128, 104, 255), g.ghost.why && *g.ghost.why ? claim_named(s, g.me, g.ghost.pos, g.ghost.why, named, sizeof named) : "Can't be placed here");
        else if (cost_lacks(s, d->cost, d->cost_count)) plated(cx, status, 20, C_ACCENT, cost_lacks(s, d->cost, d->cost_count));
        else { char text[40]; snprintf(text, sizeof text, "Stability %.0f%%", (double)(g.ghost.stability * 100)); plated(cx, status, 18, g.ghost.stability > 0.35f ? C_GOOD : C_ACCENT, text); }
    } else if (me()->target.kind == BODY_PIECE && s->pieces[me()->target.index].used) {
        const piece *p = &s->pieces[me()->target.index];
        const piece_def *d = &s->c->pieces[p->def];
        ui_text(cx, y - 6, 20, C_TEXT, CENTER, d->name);
        char state[64];
        snprintf(state, sizeof state, "Condition %.0f%%   Stability %.0f%%", (double)(p->hp / d->hp * 100), (double)(p->stability * 100));
        plated(cx, status, 18, C_TEXT, state);
        char whose[64];
        if (g.build_tool != BUILD_REPAIR && piece_refused(s, me()->target.index, whose, sizeof whose)) ui_text(cx, y + 20, 15, RGBA(255, 128, 104, 255), CENTER, whose);
        else if (g.build_tool == BUILD_UPGRADE) {
            if (d->upgrade_to == NONE16) ui_text(cx, y + 20, 15, C_TEXT, CENTER, "Nothing better to upgrade to");
            else cost_line(s, cx, y + 20, s->c->pieces[d->upgrade_to].cost, s->c->pieces[d->upgrade_to].cost_count, 15);
        }
        if (g.build_tool == BUILD_REMOVE) {
            static u32 of = NONE32;                              /* counted a few times a second, not every frame */
            static float at;
            static int rests;
            if (of != me()->target.index || g.time > at + 0.3f || g.time < at) { of = me()->target.index; at = g.time; rests = build_rests(s, of); }
            char text[80];
            snprintf(text, sizeof text, rests == 1 ? "%d piece rests on this and falls with it. Click twice" : "%d pieces rest on this and fall with it. Click twice", rests);
            if (rests && !piece_refused(s, of, whose, sizeof whose)) plated(cx, ui.h * 0.5f + 62, 16, C_BAD, text);
        }
        if (g.build_tool >= BUILD_LINK_POWER && g.build_tool <= BUILD_LINK_ITEM && p->device != NONE16) {
            const net_info n = network_info(s, p->device, (link_kind)(g.build_tool - BUILD_LINK_POWER));
            if (s->rules.online) {                          /* a client is not told the grid's numbers; the pipes' it is, of the device it looks at */
                if (g.build_tool == BUILD_LINK_POWER) ui_text(cx, y + 20, 15, C_ACCENT, CENTER, machine_powered(s, p->device) ? "This grid has power" : "This grid has no power");
                else if (g.build_tool == BUILD_LINK_WATER && online_now.pipes.dev == p->device) ui_textf(cx, y + 20, 15, C_COLD, CENTER, "Pipes: %.1f l/min made, %.1f used, %.0f of %.0f l stored%s", (double)online_now.pipes.made, (double)online_now.pipes.used, (double)online_now.pipes.stored, (double)online_now.pipes.capacity, online_now.pipes.dirty ? ", not drinkable" : "");
            }
            else if (g.build_tool == BUILD_LINK_POWER) ui_textf(cx, y + 20, 15, C_ACCENT, CENTER, "Grid: %.0f W made, %.0f W used, %.0f of %.0f Wh stored, %d devices", (double)n.made, (double)n.used, (double)n.stored, (double)n.capacity, n.devices);
            else if (g.build_tool == BUILD_LINK_WATER) ui_textf(cx, y + 20, 15, C_COLD, CENTER, "Pipes: %.1f l/min made, %.1f used, %.0f of %.0f l stored%s", (double)n.made, (double)n.used, (double)n.stored, (double)n.capacity, device_water_dirty(s, p->device) ? ", not drinkable" : "");
        }
    }
    ui_text(cx, y + 46, 15, C_TEXT, CENTER, g.build_tool == BUILD_PLACE ? "Left click place   Wheel turn 15\u00b0   R turn 90\u00b0   1 to 8 in hand   Q next tool   B pieces   Right click leave"
        : g.build_tool <= BUILD_LINK_ITEM ? "Left click one device, then the other   R cut its links   Q next tool   Right click leave" : "Left click apply   Q next tool   B pieces   Right click leave");
}

/* Dots over what hands can take, near enough to walk to and in plain sight. The one E would take gets a ring, the one
 * closest to the crosshair its name. Asked for a few times a second, drawn every frame. */

static int on_screen(vec3 at, float *x, float *y) {
    const vec3 ahead = look_dir(g.eye_yaw, g.eye_pitch), right = v3(cosf(g.eye_yaw), 0, -sinf(g.eye_yaw)), up = v3_cross(right, ahead), to = v3_sub(at, g.eye);
    const float z = v3_dot(to, ahead), k = ui.h * 0.5f / (maxf(z, 0.1f) * tanf(g.fov * PI_F / 360));
    *x = ui.w * 0.5f + v3_dot(to, right) * k;
    *y = ui.h * 0.5f - v3_dot(to, up) * k;
    return z > 0.3f && *x > 0 && *x < ui.w && *y > 0 && *y < ui.h;
}
static void marks_find(const sim *s) {
    enum { FAR = 18, BODIES = 512 };
    static u32 bodies[BODIES];
    if (g.time >= mark_at && g.time < mark_at + 0.2f) return;
    mark_at = g.time;
    mark old[COUNT(marks)];
    const int before = mark_count, n = phys_sphere(s->phys, g.eye, FAR, BODY_BIT(BODY_NODE), bodies, BODIES);
    memcpy(old, marks, sizeof old);
    mark_count = 0;
    for (int i = 0; i < n; i++) {
        const phys_body *b = phys_get(s->phys, bodies[i]);
        if (!b || b->box_count || !s->c->nodes[s->layout->nodes[b->owner].type].pickup) continue;
        const float dist = v3_dist(b->pos, g.eye);
        int at = mark_count < (int)COUNT(marks) ? mark_count++ : mark_count;       /* the nearest ones, near first */
        while (at > 0 && marks[at - 1].dist > dist) { if (at < (int)COUNT(marks)) marks[at] = marks[at - 1]; at--; }
        if (at < (int)COUNT(marks)) marks[at] = (mark){ .node = b->owner, .at = v3_add(b->pos, v3(0, 0.42f, 0)), .dist = dist };
    }
    for (int i = 0; i < mark_count; i++) {
        mark *const m = &marks[i];
        for (int k = 0; k < before; k++) if (old[k].node == m->node) m->shown = old[k].shown;
        const vec3 to = v3_sub(m->at, g.eye);
        ray_hit hit;
        m->free = !phys_raycast(s->phys, g.eye, v3_mul(to, 1 / maxf(m->dist, 0.1f)), m->dist - 0.4f, BODY_SOLID, PHYS_NONE, &hit);
    }
}
static void marks_draw(const sim *s) {
    if (set.marks <= 0 || g.building || g.scope > 0.1f || me()->swing > 0) return;
    marks_find(s);
    const float cx = ui.w * 0.5f, cy = ui.h * 0.5f;
    const sim_target *t = &me()->target;
    float nearest = 150, nx = 0, ny = 0, na = 0;
    const char *name = 0;
    for (int i = 0; i < mark_count; i++) {
        mark *const m = &marks[i];
        const int aimed = t->kind == BODY_NODE && t->index == m->node;
        m->shown += ((float)(m->free && !s->nodes[m->node].gone) - m->shown) * (1 - expf(-ui.dt * 8));
        float x, y;
        const float a = m->shown * (1 - smoothf(11, 18, m->dist));
        if (a < 0.03f || !on_screen(m->at, &x, &y)) continue;
        const float r = aimed ? 5 : lerpf(4.5f, 3, clampf(m->dist / 16, 0, 1));
        ui_box((rect){ x - r - 1.5f, y - r - 1.5f, 2 * r + 3, 2 * r + 3 }, RGBA(10, 12, 13, (u32)(130 * a)), r + 1.5f);
        ui_box((rect){ x - r, y - r, 2 * r, 2 * r }, fade(aimed ? C_ACCENT : C_TEXT, a * 0.95f), r);
        if (aimed) ui_arc(x, y, 11, 2, 0, 1, fade(C_ACCENT, a));
        const float off = hypotf(x - cx, y - cy);
        if (aimed || off >= nearest) continue;
        nearest = off; nx = x; ny = y; na = a;
        name = s->c->nodes[s->layout->nodes[m->node].type].name;
    }
    if (!name || t->kind == BODY_NODE || t->kind == BODY_DROP) return;             /* the prompt has the word */
    const float w = ui_width(name, 15) + 14;
    ui_box((rect){ nx - w * 0.5f, ny - 32, w, 21 }, RGBA(10, 12, 13, (u32)(130 * na)), 3);
    ui_text(nx, ny - 31, 15, fade(C_TEXT, na), CENTER, name);
}

/* The first steps, each shown until it is done. The first ones count along, so that nobody has to look up a recipe */
static void add_line(char *out, size_t size, const char *fmt, ...) {
    const size_t n = strlen(out);
    va_list v;
    va_start(v, fmt);
    if (n < size) vsnprintf(out + n, size - n, fmt, v);
    va_end(v);
}
static int need_line(const sim *s, char *out, size_t size, const char *name, const ingredient *q) {
    const int own = craft_have(s, q);
    char from[96], count[48];
    craft_sources(s->c, q, from, sizeof from);
    have_text(count, sizeof count, own, q->count, ingredient_stored(s->c, q, chests_around(s)));
    add_line(out, size, own >= q->count ? "\n%s: %s, enough" : "\n%s: %s%s%s", name, count, from[0] ? ", from " : "", from);
    return own >= q->count;
}
/* Where the plant stands that gives most of an item: the nearest one, else the land it grows in */
static void grows_line(const sim *s, char *out, size_t size, u16 item) {
    static const char *const winds[8] = { "north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west" };
    static float at = -10, dist; static const char *wind;
    const int best = craft_best_source(s->c, item);
    if (best < 0) return;
    if (g.time < at || g.time > at + 1) {
        const vec3 p = me()->body.pos;
        at = g.time; dist = 150;
        for (int i = 0; i < s->layout->node_count; i++) {
            const node_spawn *const n = &s->layout->nodes[i];
            if (n->type != best || s->nodes[i].gone) continue;
            const float x = n->pos.x - p.x, z = n->pos.z - p.z, d = hypotf(x, z);
            if (d < dist) { dist = d; wind = winds[(int)roundf(atan2f(x, -z) / (PI_F / 4) + 8) % 8]; }
        }
    }
    const node_def *const d = &s->c->nodes[best];
    add_line(out, size, "\n%s: hit it with the left mouse button.", d->name);
    if (dist < 150) { add_line(out, size, " The nearest is %.0f m to the %s.", (double)dist, wind); return; }
    for (int b = 0, n = 0; b < BIOME_COUNT; b++) if (d->density[b] >= 0.5f) add_line(out, size, "%s%s", n++ ? ", " : " It grows in the grass of: ", biome_names[b]);
}

/* What teaches most cheaply: things made by hand that were not taken apart yet */
static int cheap_line(const sim *s, char *out, size_t size) {
    int taught = 0, n = 0;
    for (int i = 0; i < s->c->item_count; i++) taught += me()->studied[i] != 0;
    for (int i = 0; i < s->c->recipe_count && n < 4; i++) {
        const recipe_def *const r = &s->c->recipes[i];
        const item_def *const d = &s->c->items[r->outputs[0].item];
        if (r->station != STATION_HAND || !recipe_known(s, g.me, i) || !d->insight || d->kind == ITEM_MATERIAL || me()->studied[r->outputs[0].item]) continue;
        add_line(out, size, "%s%s", n++ ? ", " : " Cheap ones: ", d->name);
    }
    return taught;
}

static void hint_card(const char *title, const char *text) {
    const float w = 360, x = ui.w - w - 34, th = ui_wrap(0, 0, w - 28, 16, 0, text), h = th + 48;
    ui_box((rect){ x, 150, w, h }, RGBA(14, 16, 17, 170), 5);
    ui_box((rect){ x, 150, 4, h }, C_ACCENT, 2);
    ui_text(x + 16, 158, 19, C_ACCENT, LEFT, title);
    ui_wrap(x + 16, 184, w - 28, 16, C_TEXT, text);
}

/* The first evenings, until there is a bed under a roof */
static int night_hint(sim *s) {
    const float day = day_fraction(s->time);
    if (day_index(s->time) > 2 || (day > 0.23f && day < 0.68f) || (me()->bed_piece != NONE32 && me()->life.sheltered)) return 0;
    char text[420];
    snprintf(text, sizeof text, "The night is dark and cold. It is warmest in a hut with floor, walls, roof and door, all closed, and a fire burning inside. In the open, stay close to a fire.%s",
             me()->bed_piece == NONE32 ? " Put a bedroll beside it (B, under Comfort) and press E on it to sleep until morning." : " Sleep in your bed near a fire.");
    const int roll = me()->bed_piece == NONE32 ? content_find_piece(s->c, "bed_roll") : -1;
    for (int i = 0; roll >= 0 && i < s->c->pieces[roll].cost_count; i++) {
        const amount *const a = &s->c->pieces[roll].cost[i];
        const ingredient q = { .item = a->item, .count = (typeof(q.count))a->count };
        need_line(s, text, sizeof text, s->c->items[a->item].name, &q);
    }
    hint_card("Warm through the night", text);
    return 1;
}

static void hints(sim *s) {
    enum { STEPS = 10, INSIGHT = 4 };
    if (set.hints <= 0 || hint_step >= STEPS) return;
    hint_step = maxi(hint_step, mini(lessons_learned(), STEPS));
    if (hint_step >= STEPS) return;
    const player *p = me();
    const content *c = s->c;
    int bench = 0, roof = p->life.sheltered, fire = 0, lit = 0, axe = -1;
    for (int i = 0; i < BAG_SLOTS; i++) {
        if (axe >= 0 || stack_empty(&p->bag[i])) continue;
        item_stats st;
        stack_stats(c, &p->bag[i], &st);
        if (st.v[STAT_chop] > 0) axe = i;
    }
    for (int i = 0; i < s->device_top; i++) if (s->devices[i].used) {       /* theirs and their crew's: a stranger's fire teaches nobody */
        const piece *b = &s->pieces[s->devices[i].piece];
        const piece_def *d = &c->pieces[b->def];
        if (d->device == DEVICE_STATION && (!s->rules.online || friends(s, person_of(s, g.me), b->owner))) { if (d->station == STATION_CAMPFIRE) { fire = 1; lit |= s->devices[i].active; } else bench = 1; }
    }
    const int settled = me()->stats.built > 4 || bench;                      /* no beginner, whatever the bag holds now */
    char find[640] = "", wood[200], burn[420] = "", learn[420] = "";
    int all = 1, logs = 0;
    if (hint_step == 0) {
        const int r = content_find_recipe(c, "hatchet_stone");
        snprintf(find, sizeof find, "WASD to walk, Shift to run, T to run on by itself. A dot marks what can be picked up: go there and press E. For a stone hatchet:");
        for (int i = 0; r >= 0 && i < c->recipes[r].input_count; i++) {
            const ingredient *q = &c->recipes[r].inputs[i];
            all &= need_line(s, find, sizeof find, q->item != NONE16 ? c->items[q->item].name : "Stone", q);
            if (craft_have(s, q) < q->count) grows_line(s, find, sizeof find, q->item);
        }
        const int torch = content_find_item(c, "torch");
        for (int i = 0; i < HOTBAR; i++) if (torch >= 0 && !stack_empty(&p->bag[i]) && p->bag[i].item == torch) { add_line(find, sizeof find, "\nYou have a torch for the night: key %d.", i + 1); break; }
    }
    const int log_item = content_find_item(c, "log");
    if (log_item >= 0) logs = slots_count(p->bag, BAG_SLOTS, (u32)log_item);
    if (axe < 0) snprintf(wood, sizeof wood, "Make another hatchet: press C.");
    else if (axe >= HOTBAR) snprintf(wood, sizeof wood, "Open the inventory (Tab) and drag the hatchet to the bottom row.");
    else if (axe != p->hotbar) snprintf(wood, sizeof wood, "Press %d to take the hatchet in your hand.", axe + 1);
    else snprintf(wood, sizeof wood, "Walk up to a tree and hit it with the left mouse button until it falls. Logs: %d of 4.", mini(logs, 4));
    const int cf = content_find_piece(c, "campfire");
    if (!fire && cf >= 0) {
        /* Online not every place will do: say so before the ghost turns red */
        const vec3 camp = s->layout->pois[0].pos;
        const float out = hypotf(p->body.pos.x - camp.x, p->body.pos.z - camp.z);
        char named[64];
        const char *const why = claim_named(s, g.me, p->body.pos, claim_problem(s, g.me, p->body.pos, cf), named, sizeof named);
        if (why && out < START_CLEAR + 3) snprintf(burn, sizeof burn, "Nothing is built where people arrive. Go %.0f m further away from the camp, there press B, choose Campfire under Production, and place it with the left mouse button.", (double)ceilf(START_CLEAR + 5 - out));
        else if (why) snprintf(burn, sizeof burn, "Not here: %c%s. Go a bit further, there press B, choose Campfire under Production, and place it with the left mouse button.", *why | 32, why + 1);
        else snprintf(burn, sizeof burn, "Press B, choose Campfire under Production, and place it with the left mouse button.");
        for (int i = 0; i < c->pieces[cf].cost_count; i++) {
            const amount *a = &c->pieces[cf].cost[i];
            const ingredient q = { .item = a->item, .count = (typeof(q.count))a->count };
            need_line(s, burn, sizeof burn, c->items[a->item].name, &q);
        }
    } else snprintf(burn, sizeof burn, "Look at the campfire and press E. Shift-click sticks or logs in your bag to put them in: it lights by itself. It warms you, cooks food and boils water.");
    int taught = 0;
    if (hint_step == INSIGHT) {
        snprintf(learn, sizeof learn, "Research (N) costs insight. You get some when you dismantle a kind of thing for the first time: click it in the inventory (Tab), then Dismantle.");
        taught = cheap_line(s, learn, sizeof learn);
        add_line(learn, sizeof learn, "\nKinds taken apart: %d of 3", mini(taught, 3));
    }
    u32 studied = 0;
    for (int i = 0; i < c->research_count; i++) studied += me()->known[i] == 1;
    const struct { const char *title, *text; int done; } steps[STEPS] = {
        { "Sticks, stones and fibre", find, all || axe >= 0 || settled },
        { "Make a hatchet", "Press C, choose Stone hatchet in the list and click Craft. Your hands are enough. A stone pickaxe, for rocks, is made the same way.", axe >= 0 || settled },
        { "Gather wood", wood, (axe >= 0 && logs >= 4) || fire || settled },
        { "Make a fire", burn, lit || settled },
        { "Insight", learn, taught >= 3 || studied > 3 },
        { "Shelter", "Build a foundation, walls and a roof. Weather hurts out in the open.", roof && me()->stats.built > 4 },
        { "A place to work", "Build a workbench. Better stations unlock better recipes.", bench },
        { "Learn", "Dismantle every new kind of thing you find and spend the insight at N. Ruins hold blueprints.", studied > 3 },
        { "Survive a raid", "Heat and noise draw attention. Walls, traps and turrets answer.", me()->stats.raids_survived > 0 },
        { "The climate station", "Follow the blue marker. The core needs five parts, one from each era. Repair it to end this.", s->climate_stage >= 5 },
    };
    if (steps[hint_step].done) { lessons_learn(++hint_step); return; }       /* the texts of the next one come with the next frame */
    if (hint_step >= INSIGHT && night_hint(s)) return;
    hint_card(steps[hint_step].title, steps[hint_step].text);
}

static int in_window(void) { return g.win && g.win != WIN_PAUSE && g.win < WIN_SETTINGS; }

static void over_line(float right, float w, float y, color c, float a, const char *text) {
    const float wide = minf(ui_width(text, 17) + 2, w - 22);
    ui_box((rect){ right - wide - 22, y, wide + 22, 24 }, RGBA(14, 16, 17, (u32)(200 * a)), 4);
    ui_fit(right - wide - 11, y + 1, wide, 17, fade(c, a), text);
}
/* Beside the tabs, the last thing said nearest to the window; on a narrow screen below it. free_x: where the tabs end */
void hud_over_window(sim *s, rect r, float free_x) {
    if (set.hud <= 0 || me()->life.dead) return;
    const float edge = minf(r.x + r.w, ui.w - 190), space = edge - free_x - 10;
    const int above = space > 340;
    const float right = above ? edge : r.x + r.w, w = above ? space : r.w - 380, step = above ? -27 : 27;
    float y = above ? r.y - 32 : r.y + r.h + 4;
    char t[220];
    int left = above ? 3 : 2;
    const base_state *const raided = raid_at(s, me()->body.pos);
    if (raided && raided->raid) {
        if (raided->raid == 1) snprintf(t, sizeof t, "Raid in %.0f s", (double)raided->timer); else snprintf(t, sizeof t, "UNDER ATTACK, wave %d", raided->raid - 1);
        over_line(right, w, y, raided->raid == 1 ? C_ACCENT : C_BAD, 1, t);
        y += step; left--;
    }
    if (banner_t > 0) { snprintf(t, sizeof t, banner_sub[0] ? "%s. %s" : "%s", banner, banner_sub); over_line(right, w, y, C_TEXT, minf(1, banner_t), t); y += step; left--; }
    for (int i = note_count - 1; i >= 0 && left > 0; i--, left--, y += step) {
        const note *const n = &notes[i];
        if (n->item >= 0) snprintf(t, sizeof t, "+%d  %s", n->count, s->c->items[n->item].name); else snprintf(t, sizeof t, "%s", n->text);
        over_line(right, w, y, n->c, minf(1, (6 - n->age) * 1.2f), t);
    }
}

static void hud_all(sim *s) {
    hit_mark = maxf(0, hit_mark - ui.dt);
    kill_mark = maxf(0, kill_mark - ui.dt);
    harm_frame(s);
    pain_draw(s);
    for (int i = 0; i < note_count;) { notes[i].age += ui.dt; if (notes[i].age > 6) { memmove(notes + i, notes + i + 1, sizeof *notes * (size_t)(note_count - i - 1)); note_count--; } else i++; }
    full_frame(s);
    if (me()->life.sleeping) { ui_head(ui.w * 0.5f, ui.h * 0.16f, 64, 0.08f, C_TEXT, CENTER, "SLEEPING"); clock_box(s); return; }
    if (!g.win) emote_draw();
    if (g.scope > 0.02f && !g.win) scope_view(g.scope);
    if (set.hud <= 0 || me()->life.dead) return;
    compass(s);
    clock_box(s);
    vitals();
    hotbar(s);
    if (g.building && !g.win) build_help(s);
    if (!g.win) { marks_draw(s); crosshair(s); }
    if (!g.win) hints(s);
    const int covered = in_window();                           /* hud_over_window says it all then */
    for (int i = 0; i < note_count && !covered; i++) {
        const note *n = &notes[i];
        const float a = minf(1, (6 - n->age) * 1.2f), y = ui.h * 0.42f + (float)i * 27;
        char t[160];
        if (n->item >= 0) snprintf(t, sizeof t, "+%d  %s", n->count, s->c->items[n->item].name); else snprintf(t, sizeof t, "%.150s", n->text);
        ui_box((rect){ 34, y, ui_width(t, 17) + 22, 24 }, RGBA(14, 16, 17, (u32)(150 * a)), 4);
        ui_text(45, y + 1, 17, fade(n->c, a), LEFT, t);
    }
    if (me()->craft[0].count && !g.win) {
        const recipe_def *r = &s->c->recipes[me()->craft[0].recipe];
        ui_textf(ui.w * 0.5f, ui.h - 160 - (g.building ? 180 : 0), 16, C_TEXT, CENTER, "Making %s", r->name);
        ui_bar((rect){ ui.w * 0.5f - 90, ui.h - 136 - (g.building ? 180 : 0), 180, 8 }, me()->craft[0].progress / maxf(r->seconds, 0.01f), C_ACCENT);
    }
    const vec3 p = me()->body.pos;
    for (int i = 1; i < s->layout->poi_count; i++) {           /* a name when a place is reached */
        const poi *q = &s->layout->pois[i];
        const float dx = q->pos.x - p.x, dz = q->pos.z - p.z;
        place_seen[i] = maxf(0, place_seen[i] - ui.dt);
        if (dx * dx + dz * dz < q->radius * q->radius) { if (place_seen[i] <= 0) show_banner(poi_name((world_map)s->ground->map, (poi_kind)q->kind), biome_names[q->biome]); place_seen[i] = 300; }
    }
    if (s->ground->cave_count) {                                 /* and when one steps into a cave */
        static float told;
        told = maxf(0, told - ui.dt);
        if (cave_in(s->ground, v3_add(p, v3(0, 1, 0))) >= 0) { if (told <= 0) show_banner("Cave", biome_names[terrain_biome(s->ground, p.x, p.z)]); told = 300; }
    }
    banner_t = maxf(0, banner_t - ui.dt);
    if (banner_t > 0 && !covered) {
        const float a = minf(1, banner_t) * smoothf(5, 4.5f, banner_t);
        ui_text(ui.w * 0.5f, ui.h * 0.2f, 46, fade(C_TEXT, a), CENTER, banner);
        ui_box((rect){ ui.w * 0.5f - 90 * a, ui.h * 0.2f + 60, 180 * a, 2 }, fade(C_ACCENT, a), 1);
        ui_text(ui.w * 0.5f, ui.h * 0.2f + 70, 20, fade(C_TEXT, a), CENTER, banner_sub);
    }
    const float raid_y = foe_draw(s) && !covered ? 134 : 92;
    const base_state *const raided = raid_at(s, me()->body.pos);
    const int raid = raided ? raided->raid : 0;
    if (raid == 1 && !raid_told) show_banner("Raid incoming", raid_cause(s, raided->pos));
    raid_told = raid;
    if (covered) return;
    if (!raided || raided->raid < 1) return;
    char t[48];
    if (raided->raid == 1) snprintf(t, sizeof t, "Raid in %.0f s", (double)raided->timer); else snprintf(t, sizeof t, "UNDER ATTACK, wave %d", raided->raid - 1);
    const float w = ui_width(t, 24) + 36;
    ui_box((rect){ ui.w * 0.5f - w * 0.5f, raid_y - 7, w, 38 }, RGBA(10, 12, 13, 170), 3);     /* reads against a bright sky */
    ui_text(ui.w * 0.5f, raid_y, 24, raided->raid == 1 ? C_ACCENT : fade(RGBA(255, 96, 80, 255), 0.75f + 0.25f * sinf(g.time * 5)), CENTER, t);
}

/* Most of it is written right on the picture, which may be a white sky or snow */
void hud_draw(sim *s) { ui_rim(1); hud_all(s); ui_rim(0); }
