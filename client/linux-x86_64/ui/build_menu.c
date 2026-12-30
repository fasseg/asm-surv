#include "ui/screens.h"
#include <stdio.h>

static int category; static float scroll;

const char *cost_lacks(const sim *s, const amount *cost, int count) {
    static char text[96];
    return !me()->cheats.build_free && stock_lacks(s, g.me, chests_around(s), cost, count, 1, text, sizeof text) ? text : 0;
}
static int in_bag(const amount *a) { return slots_count(me()->bag, BAG_SLOTS, a->item); }
static int in_chests(const sim *s, const amount *a) { return stock_count(chests_around(s), a->item); }

void cost_line(sim *s, float cx, float y, const amount *cost, int count, float size) {
    char t[5][96];
    float w = 0;
    for (int brief = 0; brief < 2 && (!brief || w > 790); brief++) {        /* wider than the box behind it: without what is where */
        w = 0;
        for (int i = 0; i < count; i++) {
            const int stored = in_chests(s, &cost[i]), own = in_bag(&cost[i]) + stored;
            snprintf(t[i], sizeof t[i], stored && !brief ? "%s %d/%u (%d in chests)" : "%s %d/%u", s->c->items[cost[i].item].name, own, cost[i].count, stored);
            w += ui_width(t[i], size) + 18;
        }
    }
    float x = cx - (w - 18) * 0.5f;
    for (int i = 0; i < count; i++) {
        const int ok = in_bag(&cost[i]) + in_chests(s, &cost[i]) >= cost[i].count || me()->cheats.build_free;
        x += ui_text(x, y, size, ok ? C_GOOD : C_BAD, LEFT, t[i]) + 18;
    }
}

void build_draw(sim *s, rect r) {
    static const char *const names[] = { "Structure", "Production", "Power", "Water", "Storage", "Defence", "Comfort" };
    const content *c = s->c;
    for (int i = 0; i < 7; i++) if (ui_tab((rect){ r.x + 20 + (float)i * 130, r.y + 12, 126, 34 }, names[i], category == i)) { category = i; scroll = 0; }
    const rect view = { r.x + 20, r.y + 60, r.w - 40, r.h - 76 };
    const float w = 176, h = 168;
    const int per = maxi((int)(view.w / (w + 10)), 1);
    static int show[MAX_PIECES_DEF];
    int n = 0;
    for (int t = 0; t < 4; t++) for (int i = 0; i < c->piece_count; i++)
        if (c->pieces[i].category == category && c->pieces[i].tier == t && (c->pieces[i].cost_count || me()->cheats.build_free)) show[n++] = i;
    const float top = ui_scroll(view, &scroll, (float)((n + per - 1) / per) * (h + 10));
    for (int k = 0; k < n; k++) {
        const piece_def *d = &c->pieces[show[k]];
        const rect q = { view.x + (float)(k % per) * (w + 10), top + (float)(k / per) * (h + 10), w, h };
        if (q.y > view.y + view.h || q.y + h < view.y) continue;
        const int known = d->research == NONE16 || me()->known[d->research] == 1 || me()->cheats.build_free, over = ui_hover(q);
        int rich = 1;
        for (int i = 0; i < d->cost_count; i++) rich &= in_bag(&d->cost[i]) + in_chests(s, &d->cost[i]) >= d->cost[i].count;
        ui_box(q, over && known ? C_HOVER : C_SLOT, 5);
        ui_border(q, over && known ? C_ACCENT : C_LINE, 5, 1);
        ui_model_icon((rect){ q.x + 34, q.y + 6, 108, 108 }, d->model, known ? 0xffffffff : 0x60808080);
        ui_text(q.x + w * 0.5f, q.y + 116, 15, known ? C_TEXT : C_DIM, CENTER, d->name);
        char learn[64] = "";
        if (!known) { snprintf(learn, sizeof learn, "Research: %s", c->research[d->research].name); if (ui_width(learn, 13) > w - 8) snprintf(learn, sizeof learn, "%s", c->research[d->research].name); }
        ui_text(q.x + w * 0.5f, q.y + 138, 13, !known ? C_ACCENT : rich || me()->cheats.build_free ? C_GOOD : C_DIM, CENTER, !known ? learn : rich || me()->cheats.build_free ? "ready" : "short on materials");
        if (!over) continue;
        char b[700];
        size_t m = (size_t)snprintf(b, sizeof b, "%s\n", d->desc);
        #define ADD(...) if (m < sizeof b) m += (size_t)snprintf(b + m, sizeof b - m, __VA_ARGS__)
        for (int i = 0; i < d->cost_count; i++) {
            char count[48];
            const int stored = in_chests(s, &d->cost[i]);
            have_text(count, sizeof count, in_bag(&d->cost[i]) + stored, d->cost[i].count, stored);
            ADD("\n%s  %s", c->items[d->cost[i].item].name, count);
        }
        ADD("\n\nCondition %.0f", (double)d->hp);
        if (d->power != 0) ADD("\n%s %.0f W", d->power > 0 ? "Makes" : "Uses", (double)fabsf(d->power));
        if (d->power_store > 0) ADD("\nStores %.0f Wh", (double)d->power_store);
        if (d->water != 0) ADD("\n%s %.1f litres a minute", d->water > 0 ? "Gives" : "Uses", (double)fabsf(d->water));
        if (d->water_store > 0) ADD("\nHolds %.0f litres", (double)d->water_store);
        if (d->slots) ADD("\n%u slots", d->slots);
        if (d->airtight) ADD("\nAirtight");
        if (!known) ADD("\n\nResearch %s first", c->research[d->research].name);
        ui_tooltip(d->name, C_TEXT, b);
        if (ui.pressed & 1) {
            if (!known) { ui_beep(2); continue; }
            ui_beep(1);
            g.build_def = show[k];
            g.building = 1;
            g.build_tool = BUILD_PLACE;
            g.build_yaw = 0;
            app_open(WIN_NONE);
        }
    }
    ui_scroll_end();
}
