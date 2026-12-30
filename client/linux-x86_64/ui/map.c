#include "ui/online.h"
#include "ui/screens.h"
#include <stdio.h>

/* side: its name stands below (0), above (1) or to the right (2), so that marks close to each other keep theirs */
static void mark(float x, float y, color c, const char *name, int side) {
    const float w = ui_width(name, 15) + 12, nx = side == 2 ? x + 12 : x - w * 0.5f, ny = side == 0 ? y + 10 : side == 1 ? y - 31 : y - 10;
    ui_box((rect){ x - 7.5f, y - 7.5f, 15, 15 }, RGBA(0, 0, 0, 210), 7.5f);
    ui_box((rect){ x - 5.5f, y - 5.5f, 11, 11 }, c, 5.5f);
    ui_box((rect){ nx, ny, w, 21 }, RGBA(0, 0, 0, 190), 3);
    ui_text(nx + 6, ny + 1, 15, c, LEFT, name);
}

void map_draw(sim *s, rect r) {
    const float size = r.h - 30, x0 = r.x + 20, y0 = r.y + 15;
    ui_terrain((rect){ x0, y0, size, size }, -WORLD_HALF, -WORLD_HALF, WORLD_HALF, WORLD_HALF, SEA_LEVEL + s->weather.flood);
    ui_border((rect){ x0, y0, size, size }, C_LINE, 2, 2);
    #define MX(v) (x0 + ((v) + WORLD_HALF) / (2 * WORLD_HALF) * size)
    #define MY(v) (y0 + ((v) + WORLD_HALF) / (2 * WORLD_HALF) * size)
    for (int i = 0; i < s->piece_top; i += 3) if (s->pieces[i].used && s->pieces[i].def != NONE16) ui_box((rect){ MX(s->pieces[i].pos.x) - 1.5f, MY(s->pieces[i].pos.z) - 1.5f, 3, 3 }, C_ACCENT, 0);
    for (int i = 1; i < s->layout->poi_count; i++) {
        const poi *p = &s->layout->pois[i];
        const float x = MX(p->pos.x), y = MY(p->pos.z);
        const color k = i == 1 ? C_FROST : C_TEXT;
        ui_box((rect){ x - 6, y - 6, 12, 12 }, RGBA(0, 0, 0, 190), 3);
        ui_box((rect){ x - 4, y - 4, 8, 8 }, k, 2);
        if (ui_hover((rect){ x - 12, y - 12, 24, 24 })) {
            char t[128];
            snprintf(t, sizeof t, "%s\n%.0f m away", biome_names[p->biome], (double)v3_dist(p->pos, me()->body.pos));
            ui_tooltip(poi_name((world_map)g.s->ground->map, (poi_kind)p->kind), k, t);
        }
        if (i == 1) { const float lw = ui_width(poi_name((world_map)g.s->ground->map, (poi_kind)p->kind), 15); ui_box((rect){ x - lw / 2 - 6, y + 9, lw + 12, 20 }, RGBA(0, 0, 0, 225), 3); ui_text(x, y + 9, 15, k, CENTER, poi_name((world_map)g.s->ground->map, (poi_kind)p->kind)); }
    }
    for (int i = 0; i < s->ground->cave_count; i++) {            /* the caves one has been in */
        if (!(me()->caves_seen >> i & 1)) continue;
        const vec3 at = s->ground->caves[i].pos;
        const float x = MX(at.x), y = MY(at.z);
        ui_box((rect){ x - 5, y - 5, 10, 10 }, RGBA(0, 0, 0, 190), 5);
        ui_box((rect){ x - 3, y - 3, 6, 6 }, C_DIM, 3);
        if (ui_hover((rect){ x - 12, y - 12, 24, 24 })) {
            char t[128];
            snprintf(t, sizeof t, "%s\n%.0f m away", biome_names[terrain_biome(s->ground, at.x, at.z)], (double)v3_dist(at, me()->body.pos));
            ui_tooltip("Cave", C_TEXT, t);
        }
    }
    online_map(x0, y0, size);
    const float px = MX(me()->body.pos.x), py = MY(me()->body.pos.z);
    const float hx = -sinf(g.yaw), hy = -cosf(g.yaw);
    /* The way back: where one wakes up, the camp, and what was left behind */
    const int bed = me()->bed_piece != NONE32;
    const vec3 camp = bed && s->layout->poi_count ? s->layout->pois[0].pos : me()->spawn;
    mark(MX(camp.x), MY(camp.z), C_GOOD, "Camp", 0);
    if (bed) mark(MX(me()->spawn.x), MY(me()->spawn.z), C_GOOD, "Bed", 1);
    vec3 fell[6];
    for (int i = grave_marks(fell, COUNT(fell)) - 1; i >= 0; i--) {
        char text[48];
        snprintf(text, sizeof text, "Your things %.0f m", (double)v3_dist(fell[i], me()->body.pos));
        mark(MX(fell[i].x), MY(fell[i].z), C_LOST, text, 2);
    }
    ui_line(px, py, px + hx * 18, py + hy * 18, 3, C_BAD);
    ui_box((rect){ px - 6, py - 6, 12, 12 }, C_BAD, 6);

    const float x = x0 + size + 30, w = r.x + r.w - x - 20;
    float y = r.y + 20;
    ui_head(x, y - 4, 32, 0.02f, C_TEXT, LEFT, biome_names[terrain_biome(s->ground, me()->body.pos.x, me()->body.pos.z)]);
    ui_textf(x, y + 32, 15, C_DIM, LEFT, "%.0f, %.0f   altitude %.0f m", (double)me()->body.pos.x, (double)me()->body.pos.z, (double)me()->body.pos.y);
    y += 76;
    ui_text(x, y, 20, C_COLD, LEFT, "Climate station");
    ui_bar((rect){ x, y + 30, minf(w, 260), 10 }, (float)s->climate_stage / 5, C_COLD);
    ui_textf(x, y + 48, 15, C_DIM, LEFT, "%d of 5 repairs done", s->climate_stage);
    for (int i = 0; i < 5; i++) {
        char id[24];
        snprintf(id, sizeof id, "climate_part_%d", i + 1);
        const int item = content_find_item(s->c, id);
        ui_text(x, y + 76 + (float)i * 22, 15, i < s->climate_stage ? C_GOOD : i == s->climate_stage ? C_TEXT : C_DIM, LEFT, item < 0 ? id : s->c->items[item].name);
    }
    y += 210;
    const struct { const char *n; double v; } rows[] = { { "Kills", me()->stats.kills }, { "Things made", me()->stats.crafted }, { "Pieces built", me()->stats.built }, { "Harvested", me()->stats.harvested },
        { "Raids survived", me()->stats.raids_survived }, { "Deaths", me()->stats.deaths }, { "Kilometres walked", (double)me()->stats.distance / 1000 } };
    for (size_t i = 0; i < COUNT(rows); i++) { ui_text(x, y + (float)i * 24, 16, C_DIM, LEFT, rows[i].n); ui_textf(x + minf(w, 260), y + (float)i * 24, 16, C_TEXT, RIGHT, i == 6 ? "%.1f" : "%.0f", rows[i].v); }
}
