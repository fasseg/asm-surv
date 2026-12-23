#include "ui/screens.h"
#include <stdio.h>

enum { NODE_W = 190, NODE_H = 54, STEP_X = 226, STEP_Y = 66 };
static struct { float x, y; } at[MAX_RESEARCH];
static float era_x[ERA_COUNT + 1], tall; static int ready, chosen = -1; static float pan_x, pan_y;
static float grab_x, grab_y; static int grabbed;

/* Columns by depth within the era, rows by the node's lane, moved down when taken */
static void layout(const content *c) {
    static u8 taken[ERA_COUNT * 24][32];
    static int depth[MAX_RESEARCH];
    memset(taken, 0, sizeof taken);
    memset(depth, 0, sizeof depth);
    for (int pass = 0; pass < 24; pass++) for (int i = 0; i < c->research_count; i++) for (int k = 0; k < c->research[i].prereq_count; k++) {
        const int p = c->research[i].prereqs[k];
        if (c->research[p].era == c->research[i].era) depth[i] = mini(maxi(depth[i], depth[p] + 1), 23);
    }
    float x = 0;
    for (int e = 0; e < ERA_COUNT; e++) {
        int widest = 0;
        era_x[e] = x;
        for (int i = 0; i < c->research_count; i++) {
            if (c->research[i].era != e) continue;
            int row = c->research[i].column;
            while (row < 31 && taken[e * 24 + depth[i]][row]) row++;
            taken[e * 24 + depth[i]][row] = 1;
            at[i].x = x + (float)(depth[i] * STEP_X);
            at[i].y = 44 + (float)(row * STEP_Y);
            tall = maxf(tall, at[i].y + NODE_H);
            widest = maxi(widest, depth[i]);
        }
        x += (float)((widest + 1) * STEP_X) + 36;
    }
    era_x[ERA_COUNT] = x;
    ready = 1;
}

/* The piece that opens an era, and what opens now. By the rule of station_reaches in the simulation's research.c */
static const piece_def *table_for(const content *c, int age) {
    const piece_def *t = 0;
    for (int i = 0; i < c->piece_count; i++) if (c->pieces[i].station == STATION_RESEARCH && maxi(c->pieces[i].station_tier, 1) >= age && (!t || c->pieces[i].station_tier < t->station_tier)) t = &c->pieces[i];
    return t;
}
static int table_open(const sim *s) {
    const u32 d = me()->open_device;
    if (d >= MAX_DEVICES || !s->devices[d].used) return 0;
    const piece_def *const p = &s->c->pieces[s->pieces[s->devices[d].piece].def];
    return p->station == STATION_RESEARCH ? maxi(p->station_tier, 1) : 0;
}

void research_opened(void) {
    const sim *const s = g.s;
    if (me()->open_device != NONE32 || me()->open_container != NONE32) return;
    int best = -1;
    for (int i = 0; i < s->device_top; i++) {
        const device *const d = &s->devices[i];
        if (!d->used || d->kind != DEVICE_STATION || s->c->pieces[s->pieces[d->piece].def].station != STATION_RESEARCH) continue;
        if (v3_dist(s->pieces[d->piece].pos, v3_add(me()->body.pos, v3(0, 1, 0))) >= 5) continue;       /* near_player of player.c */
        if (sim_cmd_check(s, &(sim_cmd){ .kind = CMD_USE_PIECE, .who = (u8)g.me, .a = d->piece })) continue;
        if (best < 0 || s->c->pieces[s->pieces[d->piece].def].station_tier > s->c->pieces[s->pieces[s->devices[best].piece].def].station_tier) best = i;
    }
    if (best >= 0) app_cmd(CMD_USE_PIECE, s->devices[best].piece, 0, 0);
}

/* Why not, with the names of what is missing */
static const char *why_not(const sim *s, int i, const char *why) {
    static char text[240];
    const research_def *const d = &s->c->research[i];
    if (d->blueprint_only && me()->known[i] != 2) return why;
    size_t n = 0;
    for (int k = 0; k < d->prereq_count && n < sizeof text; k++)
        if (me()->known[d->prereqs[k]] != 1) n += (size_t)snprintf(text + n, sizeof text - n, "%s%s", n ? ", " : "Research first: ", s->c->research[d->prereqs[k]].name);
    if (n) return text;
    const piece_def *const table = d->era == ERA_STONE || table_open(s) >= d->era ? 0 : table_for(s->c, d->era);
    if (!table) return why;
    snprintf(text, sizeof text, "This needs %s %c%s. Build one, stand next to it and press E", strchr("AEIOU", table->name[0]) ? "an" : "a", table->name[0] | 32, table->name + 1);
    return text;
}

void research_draw(sim *s, rect r) {
    static const char *const titles[ERA_COUNT] = { "Stone", "Scrap", "Industrial", "Electronic", "Fusion" };
    const content *c = s->c;
    if (!ready) layout(c);
    const rect view = { r.x + 12, r.y + 12, r.w - 420, r.h - 24 };
    const int inside = ui_hover(view);
    if (inside && ui.pressed & 5) { grabbed = 1; grab_x = ui.mx + pan_x; grab_y = ui.my + pan_y; }
    if (!(ui.down & 5)) grabbed = 0;
    if (grabbed) { pan_x = grab_x - ui.mx; pan_y = grab_y - ui.my; }
    if (inside) { if (ui.shift) pan_y += ui.wheel * 6; else pan_x += ui.wheel * 9; }
    pan_x = clampf(pan_x, 0, maxf(era_x[ERA_COUNT] - view.w, 0));
    pan_y = clampf(pan_y, 0, maxf(tall - view.h + 20, 0));
    ui_clip(view);
    const float ox = view.x - pan_x, oy = view.y - pan_y;
    for (int e = 0; e < ERA_COUNT; e++) {
        const float x = ox + era_x[e];
        ui_box((rect){ x - 8, view.y, era_x[e + 1] - era_x[e] - 20, view.h }, e & 1 ? RGBA(255, 255, 255, 6) : RGBA(255, 255, 255, 13), 4);
        ui_head(x, view.y + 4, 32, 0.05f, C_ACCENT, LEFT, titles[e]);
    }
    for (int i = 0; i < c->research_count; i++) for (int k = 0; k < c->research[i].prereq_count; k++) {
        const int p = c->research[i].prereqs[k];
        const float x0 = ox + at[p].x + NODE_W, y0 = oy + at[p].y + NODE_H / 2, x1 = ox + at[i].x, y1 = oy + at[i].y + NODE_H / 2;
        if (x1 < view.x || x0 > view.x + view.w) continue;
        const color l = i == chosen || p == chosen ? C_ACCENT : me()->known[p] == 1 ? RGBA(140, 150, 130, 170) : RGBA(90, 94, 94, 110);
        const float m = x1 - 16;
        ui_line(x0, y0, m, y0, 2, l);
        ui_line(m, y0, m, y1, 2, l);
        ui_line(m, y1, x1, y1, 2, l);
    }
    for (int i = 0; i < c->research_count; i++) {
        const research_def *d = &c->research[i];
        const rect n = { ox + at[i].x, oy + at[i].y, NODE_W, NODE_H };
        if (n.x + n.w < view.x || n.x > view.x + view.w) continue;
        const char *why = "";
        const int done = me()->known[i] == 1, can = !done && research_can(s, g.me, i, &why), h = ui_hover(n);
        ui_box(n, done ? RGBA(58, 78, 50, 245) : can ? RGBA(84, 60, 36, 245) : h ? C_HOVER : RGBA(38, 41, 44, 245), 5);
        ui_border(n, i == chosen ? C_TEXT : done ? C_GOOD : can ? C_ACCENT : C_LINE, 5, i == chosen ? 2 : 1);
        ui_clip((rect){ n.x + 8, n.y, n.w - 14, n.h });
        ui_text(n.x + 10, n.y + 6, 16, done || can ? C_TEXT : C_DIM, LEFT, d->name);
        if (done) ui_text(n.x + 10, n.y + 29, 13, C_GOOD, LEFT, "known");
        else ui_textf(n.x + 10, n.y + 29, 13, me()->insight >= d->cost ? C_COLD : C_DIM, LEFT, d->blueprint_only && !me()->known[i] ? "needs a blueprint" : "%u insight", d->cost);
        ui_unclip();
        if (h && ui.pressed & 1) { chosen = i; grabbed = 0; ui_beep(1); }
    }
    ui_unclip();
    const float wide = era_x[ERA_COUNT];                       /* the later eras lie to the right: a bar tells so */
    if (wide > view.w) {
        const float w = view.w / wide * view.w;
        ui_box((rect){ view.x, view.y + view.h + 4, view.w, 5 }, RGBA(255, 255, 255, 20), 2);
        ui_box((rect){ view.x + pan_x / (wide - view.w) * (view.w - w), view.y + view.h + 4, w, 5 }, C_DIM, 2);
    }

    const float x = r.x + r.w - 390, w = 370;
    ui_textf(x, r.y + 16, 24, C_COLD, LEFT, "%u insight", me()->insight);
    const float told = ui_wrap(x, r.y + 48, w, 14, C_DIM, "Dismantle finds you haven't studied yet to gain insight. Every era after the first needs its own research bench. Wheel or drag shows the later ones.");
    if (chosen < 0 || chosen >= c->research_count) return;
    const research_def *d = &c->research[chosen];
    float y = r.y + 48 + told + 18;
    ui_head(x, y - 4, 32, 0.02f, C_TEXT, LEFT, d->name);
    y += 34;
    y += ui_wrap(x, y, w, 16, C_DIM, d->desc) + 10;
    const char *why = "";
    const int can = me()->known[chosen] != 1 && research_can(s, g.me, chosen, &why);
    if (me()->known[chosen] == 1) ui_text(x, y + 6, 17, C_GOOD, LEFT, "You know this");
    else {
        char label[48];
        snprintf(label, sizeof label, "Research, %u insight", d->cost);
        if (ui_button((rect){ x, y, 230, 38 }, label, can)) app_cmd(CMD_RESEARCH, (u32)chosen, 0, 0);
        if (!can) { y += 42; y += ui_wrap(x, y, w, 15, C_BAD, why_not(s, chosen, why)) - 20; }
    }
    y += 52;
    ui_text(x, y, 16, C_DIM, LEFT, "Unlocks");
    y += 26;
    for (int i = 0; i < c->recipe_count && y < r.y + r.h - 40; i++) {
        if (c->recipes[i].research != chosen) continue;
        ui_model_icon((rect){ x, y, 34, 34 }, c->items[c->recipes[i].outputs[0].item].model, 0xffffffff);
        ui_text(x + 44, y + 2, 15, C_TEXT, LEFT, c->recipes[i].name);
        ui_text(x + 44, y + 19, 13, C_DIM, LEFT, station_text(c->recipes[i].station));
        y += 38;
    }
    for (int i = 0; i < c->piece_count && y < r.y + r.h - 40; i++) {
        if (c->pieces[i].research != chosen || !c->pieces[i].cost_count) continue;
        ui_model_icon((rect){ x, y, 34, 34 }, c->pieces[i].model, 0xffffffff);
        ui_text(x + 44, y + 2, 15, C_TEXT, LEFT, c->pieces[i].name);
        ui_text(x + 44, y + 19, 13, C_DIM, LEFT, "building");
        y += 38;
    }
}
