#include "ui/screens.h"
#include <stdio.h>

enum { CELLS = 110 };
static color cells[CELLS][CELLS]; static u64 drawn_seed; static int ready;

static void bake(const sim *s) {
    static const float base[GROUND_COUNT][3] = { { 188, 172, 132 }, { 178, 142, 98 }, { 118, 122, 72 }, { 82, 88, 62 }, { 118, 116, 112 }, { 214, 220, 226 }, { 88, 82, 60 }, { 104, 100, 98 } };
    for (int z = 0; z < CELLS; z++) for (int x = 0; x < CELLS; x++) {
        const float wx = ((float)x + 0.5f) / CELLS * 2 * WORLD_HALF - WORLD_HALF, wz = ((float)z + 0.5f) / CELLS * 2 * WORLD_HALF - WORLD_HALF;
        const float h = terrain_height(s->ground, wx, wz);
        const float light = clampf(0.72f + (h - terrain_height(s->ground, wx - 30, wz - 30)) * 0.022f, 0.35f, 1.25f);
        const float *k = base[terrain_ground(s->ground, wx, wz)];
        float r = k[0] * light, gr = k[1] * light, b = k[2] * light;
        if (h < SEA_LEVEL) { const float d = clampf(-h / 14, 0.25f, 1); r = lerpf(r, 28, d); gr = lerpf(gr, 58, d); b = lerpf(b, 70, d); }
        cells[z][x] = RGBA(clampf(r, 0, 255), clampf(gr, 0, 255), clampf(b, 0, 255), 255);
    }
    drawn_seed = s->seed;
    ready = 1;
}

void map_draw(sim *s, rect r) {
    if (!ready || drawn_seed != s->seed) bake(s);
    const float size = r.h - 30, x0 = r.x + 20, y0 = r.y + 15, c = size / CELLS;
    for (int z = 0; z < CELLS; z++) for (int x = 0; x < CELLS;) {   /* runs of one colour become one quad */
        int n = 1;
        while (x + n < CELLS && cells[z][x + n] == cells[z][x]) n++;
        ui_box((rect){ x0 + (float)x * c, y0 + (float)z * c, c * (float)n + 0.6f, c + 0.6f }, cells[z][x], 0);
        x += n;
    }
    ui_border((rect){ x0, y0, size, size }, C_LINE, 2, 2);
    #define MX(v) (x0 + ((v) + WORLD_HALF) / (2 * WORLD_HALF) * size)
    #define MY(v) (y0 + ((v) + WORLD_HALF) / (2 * WORLD_HALF) * size)
    for (int i = 0; i < s->piece_top; i += 3) if (s->pieces[i].used && s->pieces[i].def != NONE16) ui_box((rect){ MX(s->pieces[i].pos.x) - 1.5f, MY(s->pieces[i].pos.z) - 1.5f, 3, 3 }, C_ACCENT, 0);
    for (int i = 1; i < s->layout->poi_count; i++) {
        const poi *p = &s->layout->pois[i];
        const float x = MX(p->pos.x), y = MY(p->pos.z);
        const color k = i == 1 ? C_COLD : C_TEXT;
        ui_box((rect){ x - 6, y - 6, 12, 12 }, RGBA(0, 0, 0, 190), 3);
        ui_box((rect){ x - 4, y - 4, 8, 8 }, k, 2);
        if (ui_hover((rect){ x - 12, y - 12, 24, 24 })) {
            char t[128];
            snprintf(t, sizeof t, "%s\n%.0f m away", biome_names[p->biome], (double)v3_dist(p->pos, s->player.body.pos));
            ui_tooltip(poi_names[p->kind], k, t);
        }
        if (i == 1) { const float lw = ui_width(poi_names[p->kind], 15); ui_box((rect){ x - lw / 2 - 6, y + 9, lw + 12, 20 }, RGBA(0, 0, 0, 180), 3); ui_text(x, y + 9, 15, k, CENTER, poi_names[p->kind]); }
    }
    const float px = MX(s->player.body.pos.x), py = MY(s->player.body.pos.z);
    const float hx = -sinf(g.yaw), hy = -cosf(g.yaw);
    ui_box((rect){ MX(s->player.spawn.x) - 5, MY(s->player.spawn.z) - 5, 10, 10 }, C_GOOD, 5);
    ui_line(px, py, px + hx * 18, py + hy * 18, 3, C_BAD);
    ui_box((rect){ px - 6, py - 6, 12, 12 }, C_BAD, 6);

    const float x = x0 + size + 30, w = r.x + r.w - x - 20;
    float y = r.y + 20;
    ui_head(x, y - 4, 32, 0.02f, C_TEXT, LEFT, biome_names[terrain_biome(s->ground, s->player.body.pos.x, s->player.body.pos.z)]);
    ui_textf(x, y + 32, 15, C_DIM, LEFT, "%.0f, %.0f   altitude %.0f m", (double)s->player.body.pos.x, (double)s->player.body.pos.z, (double)s->player.body.pos.y);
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
    const struct { const char *n; double v; } rows[] = { { "Kills", s->stats.kills }, { "Things made", s->stats.crafted }, { "Pieces built", s->stats.built }, { "Harvested", s->stats.harvested },
        { "Raids survived", s->stats.raids_survived }, { "Deaths", s->stats.deaths }, { "Kilometres walked", (double)s->stats.distance / 1000 } };
    for (size_t i = 0; i < COUNT(rows); i++) { ui_text(x, y + (float)i * 24, 16, C_DIM, LEFT, rows[i].n); ui_textf(x + minf(w, 260), y + (float)i * 24, 16, C_TEXT, RIGHT, i == 6 ? "%.1f" : "%.0f", rows[i].v); }
}
