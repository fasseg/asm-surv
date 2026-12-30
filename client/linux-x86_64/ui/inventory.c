#include "ui/crew.h"
#include "ui/screens.h"
#include <stdio.h>

static u32 drag = NONE32, selected = NONE32; static int drag_count; static float drag_x, drag_y; static int drag_moved;
static u32 over = NONE32;

color quality_color(int q) { return q >= 85 ? RGBA(230, 166, 64, 255) : q >= 65 ? RGBA(120, 176, 214, 255) : q >= 40 ? C_TEXT : C_DIM; }

void stack_icon(const sim *s, rect r, const item_stack *st) {
    const item_def *d = &s->c->items[st->item];
    color c = 0xffffffff;
    ui_model_icon((rect){ r.x + r.w * 0.08f, r.y + r.h * 0.05f, r.w * 0.84f, r.h * 0.84f }, d->model, c);
    if (st->material != 0xff && d->material == 0xff) {         /* a dot in the colour of what it is made of */
        const float *k = s->c->materials[st->material].color;
        ui_box((rect){ r.x + r.w - 13, r.y + 5, 8, 8 }, RGBA(powf(k[0], 0.45f) * 255, powf(k[1], 0.45f) * 255, powf(k[2], 0.45f) * 255, 255), 4);
    }
    if (st->count > 1) ui_textf(r.x + r.w - 5, r.y + r.h - 21, 16, C_TEXT, RIGHT, "%u", st->count);
    item_stats v;
    stack_stats(s->c, st, &v);
    if (v.v[STAT_durability] > 0 && st->durability < v.v[STAT_durability]) {
        const float k = st->durability / v.v[STAT_durability];
        ui_bar((rect){ r.x + 5, r.y + r.h - 6, r.w - 10, 3 }, k, k > 0.5f ? C_GOOD : k > 0.2f ? C_ACCENT : C_BAD);
    }
}

static void put(char *b, size_t size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void put(char *b, size_t size, const char *fmt, ...) {
    const size_t n = strlen(b);
    va_list v;
    va_start(v, fmt);
    if (n < size) vsnprintf(b + n, size - n, fmt, v);
    va_end(v);
}

void item_tooltip(const sim *s, const item_stack *st) {
    const content *c = s->c;
    const item_def *d = &c->items[st->item];
    char b[1100] = "", title[96];
    snprintf(title, sizeof title, st->material != 0xff && d->material == 0xff ? "%s (%s)" : "%s", d->name, st->material != 0xff ? c->materials[st->material].name : "");
    put(b, sizeof b, "%s\n%s", d->desc, d->kind == ITEM_WEARABLE && d->wear < WEAR_COUNT ? wear_slot_names[d->wear] : item_kind_names[d->kind]);
    if (d->kind != ITEM_MATERIAL && st->quality) put(b, sizeof b, ", quality %u", st->quality);
    put(b, sizeof b, "\n");
    item_stats v;
    stack_stats(c, st, &v);
    int n = 0;
    for (int i = 0; i < STAT_COUNT; i++) {
        if (v.v[i] == 0 || i == STAT_durability || i == STAT_weight) continue;
        put(b, sizeof b, "%s%s %.4g", n % 3 ? "   " : "\n", stat_names[i], (double)v.v[i]);
        n++;
    }
    if (v.v[STAT_durability] > 0) put(b, sizeof b, "\ncondition %u of %.0f", st->durability, (double)v.v[STAT_durability]);
    if (d->food > 0) put(b, sizeof b, "\nfood +%.0f", (double)d->food);
    if (d->drink > 0) put(b, sizeof b, "\nwater +%.0f", (double)d->drink);
    if (d->heal > 0) put(b, sizeof b, "\nhealth +%.0f", (double)d->heal);
    if (d->fuel > 0) put(b, sizeof b, "\nburns for %.0f s", (double)d->fuel);
    if (d->material != 0xff && d->kind == ITEM_MATERIAL) {
        const material_def *m = &c->materials[d->material];
        put(b, sizeof b, "\nhard %.0f  flexible %.0f  conducts %.0f  heatproof %.0f  insulates %.0f", (double)m->hardness, (double)m->flexibility, (double)m->conductivity, (double)m->heat_resist, (double)m->insulation);
    }
    for (int i = 0; i < STACK_PARTS; i++) if (st->parts[i].item != NONE16) put(b, sizeof b, "\n+ %s", c->items[st->parts[i].item].name);
    if (d->teaches != NONE16) put(b, sizeof b, "\nteaches %s", c->research[d->teaches].name);
    if (d->insight && !me()->studied[st->item]) put(b, sizeof b, "\nDismantle once for %u insight", d->insight);
    put(b, sizeof b, "\n%.4g kg", (double)(v.v[STAT_weight] * (float)st->count));
    ui_tooltip(title, quality_color(st->quality), b);
}

/* Out of a box as much as fits, and a word about what does not. `one`: that slot of it, -1: all */
static char stayed[160]; static float stayed_at = -100;
static void take_out(const sim *s, int one) {
    const container *const k = &s->containers[me()->open_container];
    item_stack bag[BAG_SLOTS];
    memcpy(bag, me()->bag, sizeof bag);
    size_t n = 0;
    int kinds = 0;
    stayed_at = -100;
    for (int i = one < 0 ? 0 : one; i < (one < 0 ? k->slots : one + 1); i++) {
        if (stack_empty(&k->slot[i])) continue;
        item_stack st = k->slot[i];
        slots_add(s->c, bag, BAG_SLOTS, &st);
        if (stack_empty(&st) || st.count < k->slot[i].count) app_cmd(CMD_QUICK_MOVE, 200 + (u32)i, 0, 0);
        if (stack_empty(&st)) continue;
        if (++kinds <= 3 && n < sizeof stayed) n += (size_t)snprintf(stayed + n, sizeof stayed - n, "%s%s x%u", n ? ", " : "Your bag is full. Left here: ", s->c->items[st.item].name, st.count);
        else if (kinds == 4 && n < sizeof stayed) snprintf(stayed + n, sizeof stayed - n, " and more");
    }
    if (kinds) { stayed_at = g.time; ui_beep(2); }
}

static int is_bag(u32 slot) { return slot < BAG_SLOTS; }

static void dropped_on(sim *s, u32 from, u32 to) {
    const item_stack *a = slot_ptr(s, g.me, from), *b = slot_ptr(s, g.me, to);
    if (!a || !b || from == to || stack_empty(a)) return;
    const item_def *d = &s->c->items[a->item];
    if (is_bag(from) && is_bag(to) && d->kind == ITEM_PART && !stack_empty(b) && s->c->items[b->item].slots[d->part < PART_SLOT_COUNT ? d->part : 0] && d->part < PART_SLOT_COUNT)
        app_cmd(CMD_ATTACH_PART, to, from, 0);
    else app_cmd(CMD_MOVE_STACK, from, to, (u32)drag_count);
}

void slot_draw(sim *s, rect r, u32 slot, int hotkey) {
    const item_stack *st = slot_ptr(s, g.me, slot);
    const int h = ui_hover(r);
    ui_box(r, h ? C_HOVER : C_SLOT, 4);
    if (h) over = slot;
    if (st && !stack_empty(st) && !(drag == slot && drag_moved && !drag_count)) stack_icon(s, r, st);
    ui_border(r, slot == selected ? C_ACCENT : fade(C_LINE, 0.6f), 4, 1);
    if (hotkey) ui_textf(r.x + 5, r.y + 2, 12, C_DIM, LEFT, "%d", hotkey);
    if (slot >= 100 && slot < 100 + WEAR_COUNT && (!st || stack_empty(st))) ui_text(r.x + r.w * 0.5f, r.y + r.h * 0.5f - 9, 13, fade(C_DIM, 0.6f), CENTER, wear_slot_names[slot - 100]);
    if (!h || !st) return;
    if (!stack_empty(st) && drag == NONE32) {
        item_tooltip(s, st);
        if (ui.pressed & 1) {
            if (ui.shift && slot >= 200) take_out(s, (int)slot - 200);
            else if (ui.shift) app_cmd(CMD_QUICK_MOVE, slot, 0, 0);
            else { drag = slot; drag_count = ui.ctrl ? maxi(st->count / 2, 1) : 0; drag_x = ui.mx; drag_y = ui.my; drag_moved = 0; }
        }
        if (ui.pressed & 2 && is_bag(slot)) app_cmd(CMD_USE_ITEM, slot, 0, 0);
        else if (ui.pressed & 2 && slot >= 200) take_out(s, (int)slot - 200);
        else if (ui.pressed & 2) app_cmd(CMD_QUICK_MOVE, slot, 0, 0);
        if (ui.pressed & 4) split_open(s, slot);
        if (ui.typing) return;                             /* a search field has the keyboard */
        if (ui_key(K_G)) app_cmd(CMD_DROP_STACK, slot, 0, ui.ctrl ? 1 : 0);
        for (int i = 0; i < HOTBAR; i++) if (ui_key(K_1 + i)) app_cmd(CMD_MOVE_STACK, slot, (u32)i, 0);
    }
}

void slots_forget(void) { split_close(); drag = NONE32; stayed_at = -100; }

void slots_end(sim *s) {
    if (drag != NONE32) {
        const item_stack *st = slot_ptr(s, g.me, drag);
        if (fabsf(ui.mx - drag_x) + fabsf(ui.my - drag_y) > 6) drag_moved = 1;
        if (!st || stack_empty(st)) drag = NONE32;
        else if (ui.released & 1 || !(ui.down & 1)) {
            if (!drag_moved) selected = drag;
            else if (over != NONE32) dropped_on(s, drag, over);
            else if (!ui.mouse_used) app_cmd(CMD_DROP_STACK, drag, 0, (u32)drag_count);
            drag = NONE32;
        } else if (drag_moved) {
            item_stack shown = *st;
            if (drag_count) shown.count = (u16)drag_count;
            stack_icon(s, (rect){ ui.mx - 30, ui.my - 30, 60, 60 }, &shown);
        }
    }
    over = NONE32;
    split_draw(s);
}

/* The same question as dismantle() in the simulation asks: is there anything to gain */
static int can_dismantle(const item_stack *st) {
    const content *const c = g.s->c;
    const item_def *const d = &c->items[st->item];
    if (d->insight && !me()->studied[st->item]) return 1;
    for (int i = 0; i < 4; i++) if (d->salvage[i].count && d->salvage[i].item < c->item_count) return 1;
    for (int i = 0; i < STACK_PARTS; i++) if (st->parts[i].item != NONE16) return 1;
    return 0;
}

static void details(sim *s, rect r) {
    const item_stack *st = selected == NONE32 ? 0 : slot_ptr(s, g.me, selected);
    if (!st || stack_empty(st)) { selected = NONE32; ui_wrap(r.x, r.y, r.w, 15, C_DIM, "Click an item to work on it. Drag to move, Ctrl-drag takes half, a middle click splits it as you like, Shift-click moves it over, right click uses or wears it. G drops, 1 to 8 puts it on the hotbar."); return; }
    const content *c = s->c;
    const item_def *d = &c->items[st->item];
    ui_text(r.x, r.y, 20, quality_color(st->quality), LEFT, d->name);
    float y = r.y + 32;
    if (!is_bag(selected)) return;
    const float w = (r.w - 16) / 3;
    const int useful = d->kind == ITEM_CONSUMABLE || d->kind == ITEM_WEARABLE || d->kind == ITEM_BLUEPRINT;
    item_stats v;
    stack_stats(c, st, &v);
    if (ui_button((rect){ r.x, y, w, 32 }, d->kind == ITEM_WEARABLE ? "Wear" : d->kind == ITEM_BLUEPRINT ? "Study" : "Use", useful)) app_cmd(CMD_USE_ITEM, selected, 0, 0);
    if (ui_button((rect){ r.x + w + 8, y, w, 32 }, "Repair", v.v[STAT_durability] > 0 && st->durability < v.v[STAT_durability])) app_cmd(CMD_REPAIR, selected, 0, 0);
    if (ui_button((rect){ r.x + 2 * (w + 8), y, w, 32 }, "Dismantle", can_dismantle(st))) app_cmd(CMD_DISMANTLE, selected, 0, 0);
    y += 44;
    int modular = 0;
    for (int i = 0; i < PART_SLOT_COUNT; i++) modular |= d->slots[i];
    if (!modular) return;
    ui_text(r.x, y, 15, C_DIM, LEFT, "Parts. Drag a part onto the weapon to fit it.");
    y += 24;
    for (int i = 0; i < PART_SLOT_COUNT; i++) {
        if (!d->slots[i]) continue;
        int at = -1;
        for (int k = 0; k < STACK_PARTS; k++) if (st->parts[k].item != NONE16 && c->items[st->parts[k].item].part == i) at = k;
        const rect row = { r.x, y, r.w, 30 };
        ui_box(row, C_SLOT, 3);
        ui_text(row.x + 8, y + 5, 15, C_DIM, LEFT, part_slot_names[i]);
        ui_text(row.x + 90, y + 5, 15, at < 0 ? d->slots[i] == 2 ? C_BAD : C_DIM : C_TEXT, LEFT, at < 0 ? d->slots[i] == 2 ? "missing" : "empty" : c->items[st->parts[at].item].name);
        if (at >= 0 && ui_button((rect){ row.x + row.w - 74, y + 3, 70, 24 }, "Remove", 1)) app_cmd(CMD_DETACH_PART, selected, (u32)at, 0);
        y += 34;
    }
}

static void body_sheet(const sim *s, float x, float y, float w) {
    const player *p = me();
    const survival *l = &p->life;
    float total[STAT_COUNT] = { 0 };
    for (int i = 0; i < WEAR_COUNT; i++) if (!stack_empty(&p->worn[i])) { item_stats v; stack_stats(s->c, &p->worn[i], &v); for (int k = 0; k < STAT_COUNT; k++) total[k] += v.v[k]; }
    const struct { const char *n; float v; const char *unit; } rows[] = {
        { "Armour", l->armor, "" }, { "Body", l->body_temp, "\u00b0C" }, { "Cold protection", total[STAT_cold], "" }, { "Heat protection", total[STAT_heat], "" }, { "Rain", total[STAT_water], "" },
        { "Dust filter", total[STAT_dust], "" }, { "Toxin filter", total[STAT_toxin], "" }, { "Radiation", total[STAT_radiation], "" } };
    for (size_t i = 0; i < COUNT(rows); i++) {
        ui_text(x, y + (float)i * 21, 15, C_DIM, LEFT, rows[i].n);
        ui_textf(x + w, y + (float)i * 21, 15, C_TEXT, RIGHT, "%.4g%s", (double)(roundf(rows[i].v * 10) / 10), rows[i].unit);
    }
    y += 21 * (float)COUNT(rows) + 14;
    for (int i = 0; i < SKILL_COUNT; i++) {
        ui_text(x, y, 14, C_DIM, LEFT, skill_names[i]);
        ui_bar((rect){ x + w * 0.5f, y + 6, w * 0.5f, 6 }, p->skill[i] / 100, C_COLD);
        y += 20;
    }
}

void inventory_draw(sim *s, rect r) {
    const float size = 66, gap = 6, step = size + gap;
    /* Worn */
    float x = r.x + 20, y = r.y + 16;
    for (int i = 0; i < WEAR_COUNT; i++) slot_draw(s, (rect){ x + (float)(i % 3) * step, y + (float)(i / 3) * step, size, size }, 100 + (u32)i, 0);
    body_sheet(s, x, y + 3 * step + 10, 3 * step - gap);
    /* Bag: the hotbar is its first row */
    x += 3 * step + 26;
    ui_textf(x, y - 2, 17, me()->carry_weight > me()->carry_max ? C_BAD : C_DIM, LEFT, "Bag  %.1f / %.0f kg", (double)me()->carry_weight, (double)me()->carry_max);
    if (ui_button((rect){ x + 8 * step - gap - 80, y - 4, 80, 26 }, "Sort", 1)) app_cmd(CMD_SORT_BAG, 0, 0, 0);
    for (int i = 0; i < BAG_SLOTS; i++) slot_draw(s, (rect){ x + (float)(i % 8) * step, y + 30 + (float)(i / 8) * step + (i >= HOTBAR ? 10 : 0), size, size }, (u32)i, i < HOTBAR ? i + 1 : 0);
    details(s, (rect){ x, y + 30 + 5 * step + 24, 8 * step - gap, 260 });
    /* What is open */
    x += 8 * step + 26;
    if (me()->open_container < MAX_CONTAINERS && s->containers[me()->open_container].used) {
        const container *k = &s->containers[me()->open_container];
        const char *name = k->kind == 0 && k->owner < MAX_PIECES && s->pieces[k->owner].used ? s->c->pieces[s->pieces[k->owner].def].name : k->kind == 2 ? "Remains" : "Contents";
        char whose[64];
        if (k->kind == 2 && k->owner == NONE32 && k->player < MAX_PEOPLE) {
            if (k->player == me()->person) name = "Your remains";
            else if (s->people[k->player].used) { snprintf(whose, sizeof whose, "Remains of %s", person_name(s, k->player)); name = whose; }
        }
        ui_fit(x, y - 2, 5 * step - gap - 100, 17, C_DIM, name);
        if (ui_button((rect){ x + 5 * step - gap - 90, y - 4, 90, 26 }, "Take all", 1)) take_out(s, -1);
        for (int i = 0; i < k->slots; i++) slot_draw(s, (rect){ x + (float)(i % 5) * step, y + 30 + (float)(i / 5) * step, size, size }, 200 + (u32)i, 0);
        float below = y + 30 + (float)((k->slots + 4) / 5) * step + 6;
        if (g.time - stayed_at < 5) below += ui_wrap(x, below, 5 * step - gap, 16, C_BAD, stayed) + 10;
        const u32 dev = me()->open_device;
        if (dev < MAX_DEVICES && s->devices[dev].used) below += machine_state(s, x, below, 5 * step - gap, dev) + 10;
        if (dev < MAX_DEVICES && s->devices[dev].used && s->devices[dev].kind == DEVICE_SORTER) {
            const u16 f = s->devices[dev].filter;
            const int change = sim_may(s, g.me, s->devices[dev].piece, RIGHT_CHANGE);
            ui_textf(x, below, 16, C_TEXT, LEFT, "Lets through: %s", f == NONE16 ? "everything" : s->c->items[f].name);
            if (ui_button((rect){ x, below + 26, 190, 30 }, "Use selected item", change && selected != NONE32 && slot_ptr(s, g.me, selected) && !stack_empty(slot_ptr(s, g.me, selected)))) app_cmd(CMD_SET_FILTER, dev, slot_ptr(s, g.me, selected)->item, 0);
            if (ui_button((rect){ x + 200, below + 26, 110, 30 }, "Everything", change && f != NONE16)) app_cmd(CMD_SET_FILTER, dev, NONE16, 0);
        }
    } else ui_wrap(x, y + 30, 5 * step - gap, 15, fade(C_DIM, 0.8f), "Open a crate, a locker or a body with E to see its contents here.");
    slots_end(s);
}
