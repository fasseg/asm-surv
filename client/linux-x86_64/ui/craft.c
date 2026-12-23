#include "ui/screens.h"
#include <stdio.h>

static int recipe = -1, tab = -1, many = 1, only_possible;
static u16 chosen[6]; static float scroll, side_scroll; static char filter[32]; static int filter_focus;

void craft_select(int r) { recipe = r; many = 1; for (int i = 0; i < 6; i++) chosen[i] = NONE16; }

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

static int have(const sim *s, const ingredient *q) {
    int n = 0;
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
void craft_sources(const content *c, const ingredient *q, char *out, size_t size) {
    size_t n = 0;
    int listed = 0;
    out[0] = 0;
    for (int by_tool = 0; by_tool < 2 && !(by_tool && listed); by_tool++)
        for (int i = 0; i < c->node_count && listed < 3 && n < size; i++) {
            const node_def *const d = &c->nodes[i];
            const int hand = d->pickup || (d->branches && gives(c, d->finish, 1, q));
            if (hand == by_tool || !(gives(c, d->yield, 4, q) || gives(c, d->finish, 3, q)) || (n && strstr(out, d->name))) continue;
            n += (size_t)snprintf(out + n, size - n, "%s%s", listed++ ? ", " : "", d->name);
        }
}
int craft_have(const sim *s, const ingredient *q) { return have(s, q); }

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
        ui_textf(x + 44, y + 6, 15, C_TEXT, LEFT, n > 1 ? "%s x%u" : "%s", r->name, n);
        if (!i) ui_bar((rect){ x + 44, y + 28, w - 120, 5 }, (hand ? me()->craft[0].progress : s->devices[dev].progress) / maxf(r->seconds, 0.01f), C_ACCENT);
        if (ui_button((rect){ x + w - 66, y + 6, 60, 26 }, "Cancel", 1)) app_cmd(CMD_CRAFT_CANCEL, (u32)i, dev, 0);
        y += 42;
    }
    if (!any) ui_text(x, y, 15, fade(C_DIM, 0.7f), LEFT, "Nothing in the works");
}

static void station_state(sim *s, float x, float y, float w, u32 dev) {
    const device *d = &s->devices[dev];
    const piece_def *p = &s->c->pieces[s->pieces[d->piece].def];
    ui_textf(x, y, 20, C_TEXT, LEFT, "%s", p->name);
    ui_textf(x + w, y + 3, 15, d->active ? C_GOOD : C_DIM, RIGHT, d->active ? "running" : "idle");
    y += 30;
    if (p->max_temperature > 0) {
        ui_textf(x, y, 15, C_DIM, LEFT, "Heat  %.0f of %.0f\u00b0C", (double)d->temperature, (double)p->max_temperature);
        ui_bar((rect){ x, y + 20, w, 8 }, d->temperature / p->max_temperature, C_ACCENT);
        y += 36;
    }
    if (d->fuel > 0 || p->max_temperature > 0) { ui_textf(x, y, 15, d->fuel > 0 ? C_DIM : C_BAD, LEFT, d->fuel > 0 ? "Fuel for %.0f s" : "No fuel burning", (double)d->fuel); y += 22; }
    if (p->power < 0) { ui_textf(x, y, 15, d->satisfied > 0.95f ? C_DIM : C_BAD, LEFT, "Power  %.0f%% of %.0f W", (double)(d->satisfied * 100), (double)-p->power); y += 22; }
    if (ui_button((rect){ x, y + 4, 120, 30 }, s->pieces[d->piece].on ? "Turn off" : "Turn on", 1)) app_cmd(CMD_TOGGLE_DEVICE, dev, 0, 0);
    y += 46;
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

void craft_draw(sim *s, rect r) {
    const content *c = s->c;
    const u32 dev = me()->open_device < MAX_DEVICES && s->devices[me()->open_device].used && s->devices[me()->open_device].kind == DEVICE_STATION ? me()->open_device : NONE32;
    const piece_def *bench = dev == NONE32 ? 0 : &c->pieces[s->pieces[s->devices[dev].piece].def];
    static u32 last_dev = NONE32;
    if (last_dev != dev) { last_dev = dev; tab = -1; scroll = 0; craft_select(-1); }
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
    int n = 0;
    for (int i = 0; i < c->recipe_count; i++) {
        const recipe_def *q = &c->recipes[i];
        if (bench ? q->station != bench->station : q->station != STATION_HAND) continue;
        if (!recipe_known(s, g.me, i)) continue;
        if (tab >= 0 && c->items[q->outputs[0].item].kind != tab) continue;
        if (!has_text(q->name, filter)) continue;
        const char *why;
        if (only_possible && !recipe_can(s, g.me, i, dev, &why)) continue;
        shown[n++] = i;
    }
    float ly = ui_scroll(list, &scroll, (float)n * 46);
    for (int i = 0; i < n; i++, ly += 46) {
        if (ly > list.y + list.h || ly < list.y - 46) continue;
        const recipe_def *q = &c->recipes[shown[i]];
        const char *why = "";
        const int can = recipe_can(s, g.me, shown[i], dev, &why);
        const rect row = { x, ly, left - 12, 42 };
        const int h = ui_hover(row);
        ui_box(row, recipe == shown[i] ? RGBA(82, 58, 34, 235) : h ? C_HOVER : C_SLOT, 4);
        ui_model_icon((rect){ x + 5, ly + 2, 38, 38 }, c->items[q->outputs[0].item].model, can ? 0xffffffff : 0x90a0a0a0);
        ui_textf(x + 52, ly + 4, 17, can ? C_TEXT : C_DIM, LEFT, q->outputs[0].count > 1 ? "%s x%u" : "%s", q->name, q->outputs[0].count);
        ui_text(x + 52, ly + 24, 12, can ? C_GOOD : fade(C_DIM, 0.8f), LEFT, can ? "ready" : why);
        if (h && ui.pressed & 1) { craft_select(shown[i]); ui_beep(1); }
    }
    ui_scroll_end();
    if (!n) ui_wrap(x, list.y + 10, left - 20, 16, C_DIM, bench ? "Nothing known for this station yet. Research more, or look for blueprints." : "Nothing matches.");

    /* The chosen recipe */
    const float mx = x + left + 26, mw = r.w - left - 26 - 400;
    if (recipe >= 0 && recipe < c->recipe_count) {
        const recipe_def *q = &c->recipes[recipe];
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
        if (q->station_tier) k += (size_t)snprintf(line + k, sizeof line - k, ",  %s tier %u", station_names[q->station], q->station_tier);
        snprintf(line + k, sizeof line - k, ",  %s %.0f", skill_names[q->skill], (double)me()->skill[q->skill]);
        ui_text(mx, r.y + 150, 15, C_DIM, LEFT, line);
        float iy = r.y + 180;
        ui_text(mx, iy, 17, C_DIM, LEFT, q->assembles ? "Parts, they stay on the weapon" : "Needs");
        iy += 26;
        for (int i = 0; i < q->input_count; i++, iy += 58) {
            const ingredient *g_ = &q->inputs[i];
            const int own = have(s, g_), need = g_->count * many;
            char name[128];
            ingredient_name(c, g_, name, sizeof name);
            const rect row = { mx, iy, mw, 52 };
            ui_box(row, C_SLOT, 4);
            ui_text(mx + 12, iy + 6, 16, own >= need ? C_TEXT : C_BAD, LEFT, name);
            char from[96] = "";
            if (own < need) craft_sources(c, g_, from, sizeof from);
            ui_textf(mx + 12, iy + 28, 13, C_DIM, LEFT, "%d of %d%s%s%s", own, need, g_->role == 1 ? ",  sets the material" : "", from[0] ? ",  from: " : "", from);
            /* Which stack to use, best first by default */
            float bx = mx + mw - 6;
            for (int b = BAG_SLOTS - 1; b >= 0; b--) {
                const item_stack *st = &me()->bag[b];
                if (stack_empty(st) || !ingredient_matches(c, g_, st)) continue;
                bx -= 46;
                if (bx < mx + 300) break;
                const rect pick = { bx, iy + 4, 44, 44 };
                ui_box(pick, chosen[i] == b ? RGBA(92, 66, 38, 255) : C_PANEL2, 4);
                stack_icon(s, pick, st);
                ui_border(pick, chosen[i] == b ? C_ACCENT : C_LINE, 4, 1);
                if (ui_hover(pick)) { item_tooltip(s, st); if (ui.pressed & 1) { chosen[i] = chosen[i] == b ? NONE16 : (u16)b; ui_beep(1); } }
            }
        }
        for (int i = 0; i < 6; i++) if (chosen[i] != NONE16 && (i >= q->input_count || stack_empty(&me()->bag[chosen[i]]) || !ingredient_matches(c, &q->inputs[i], &me()->bag[chosen[i]]))) chosen[i] = NONE16;
        item_stack made;
        iy += 6;
        if (recipe_preview(s, g.me, recipe, chosen, dev, &made)) {
            const rect pr = { mx, iy, mw, 54 };
            ui_box(pr, C_PANEL2, 4);
            stack_icon(s, (rect){ mx + 4, iy + 3, 48, 48 }, &made);
            ui_textf(mx + 62, iy + 7, 16, quality_color(made.quality), LEFT, "Quality %u%s%s", made.quality, made.material != 0xff ? ", " : "", made.material != 0xff ? c->materials[made.material].name : "");
            ui_text(mx + 62, iy + 29, 13, C_DIM, LEFT, "Hover to see what you would get");
            if (ui_hover(pr)) item_tooltip(s, &made);
            iy += 64;
        }
        const char *why = "";
        const int can = recipe_can(s, g.me, recipe, dev, &why);
        ui_textf(mx, iy + 8, 17, C_TEXT, LEFT, "x%d", many);
        float f = (float)many;
        if (ui_slider((rect){ mx + 50, iy + 4, mw - 250, 28 }, &f, 1, 50)) many = clampi((int)roundf(f), 1, 50);
        if (ui_button((rect){ mx + mw - 180, iy, 180, 38 }, "Craft", can)) {
            sim_cmd cmd = { .kind = CMD_CRAFT, .a = (u32)recipe, .n = (u32)many, .b = dev };
            memcpy(cmd.slots, chosen, sizeof chosen);
            app_command(&cmd);
        }
        if (!can) ui_text(mx + mw, iy + 44, 15, C_BAD, RIGHT, why);
    } else ui_wrap(mx, r.y + 30, mw, 17, C_DIM, "Pick a recipe. Many ask for a kind of material, not one item: harder metal makes better blades, springy wood better bows. Quality comes from the materials, the station and your skill.");

    const float qx = r.x + r.w - 372;
    (void)side_scroll;
    if (dev == NONE32) queue_draw(s, qx, r.y + 18, 352, NONE32); else station_state(s, qx, r.y + 16, 352, dev);
    slots_end(s);
}
