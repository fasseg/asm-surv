/* The coarse plan: erosion by running water, rivers, where the POIs go and the roads between them. */
#include "world/plan.h"
#include <stdlib.h>

const char *const poi_names[POI_KIND_COUNT] = { "Shoreline Camp", "Climate Station", "Drowned Block", "Gas Station", "Bunker", "Factory",
                                                "Radio Tower", "Hospital", "Crash Site", "Scavenger Camp" };
const char *poi_name(world_map map, poi_kind kind) {
    return map != MAP_DRY ? poi_names[kind] : kind == POI_START ? "Waterside Camp" : kind == POI_DROWNED_BLOCK ? "Abandoned Block" : poi_names[kind];
}
const float poi_radius[POI_KIND_COUNT] = { 36, 62, 84, 40, 42, 62, 34, 52, 46, 34 };

static const int near8[8] = { 1, PLAN_N + 1, PLAN_N, PLAN_N - 1, -1, -PLAN_N - 1, -PLAN_N, -PLAN_N + 1 };
static const float len8[8] = { 1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f, 1, 1.41421356f };
static inline int inner(int c) { const int x = c % PLAN_N, z = c / PLAN_N; return x > 0 && z > 0 && x < PLAN_N - 1 && z < PLAN_N - 1; }
static inline float pos_x(int c) { return (float)(c % PLAN_N) * PLAN_STEP - WORLD_HALF; }
static inline float pos_z(int c) { return (float)(c / PLAN_N) * PLAN_STEP - WORLD_HALF; }
/* Cells from the nearest edge that ends in the escarpment: west and north in the region, all four in the basin */
static inline int rim_cells(const world_plan *p, int c) { const int x = c % PLAN_N, z = c / PLAN_N, e = mini(x, z); return p->map == MAP_DRY ? mini(e, mini(PLAN_N - 1 - x, PLAN_N - 1 - z)) : e; }
static inline int rim(const world_plan *p, int c) { return rim_cells(p, c) < 11; }    /* the escarpment is not eroded */
static inline float border(int c) { const int x = c % PLAN_N, z = c / PLAN_N; return PLAN_STEP * (float)mini(mini(x, z), mini(PLAN_N - 1 - x, PLAN_N - 1 - z)); }

/* ---- binary heap; ties break on the cell so the result never depends on layout ---- */
typedef struct item { float key; int cell; } item;
typedef struct heap { item *v; int n; } heap;
static inline int before(item a, item b) { return a.key < b.key || (a.key == b.key && a.cell < b.cell); }
static void push(heap *h, float key, int cell) {
    const item e = { key, cell }; int i = h->n++;
    while (i && before(e, h->v[(i - 1) / 2])) { h->v[i] = h->v[(i - 1) / 2]; i = (i - 1) / 2; }
    h->v[i] = e;
}
static item pop(heap *h) {
    const item top = h->v[0], e = h->v[--h->n]; int i = 0;
    for (;;) {
        int k = 2 * i + 1; if (k >= h->n) break;
        if (k + 1 < h->n && before(h->v[k + 1], h->v[k])) k++;
        if (!before(h->v[k], e)) break;
        h->v[i] = h->v[k]; i = k;
    }
    h->v[i] = e; return top;
}

/* ---- erosion ---- */
/* Floods inwards from the sea, or outwards from the lake where there is none. Every cell gets a neighbour nearer to
 * the sea, and `order` lists cells sea first. */
static void drain(world_plan *p, heap *h, float *filled) {
    int n = 0; h->n = 0;
    /* `order` doubles as the stack while the sea spreads from the edge. Inland pools are not sea: they overflow. */
    memset(p->sea, 0, sizeof p->sea);
    for (int c = 0; c < PLAN_CELLS; c++) {
        filled[c] = -1e9f; p->down[c] = -1;
        if ((p->map == MAP_DRY ? c == p->lake : !inner(c)) && p->h[c] <= -1) { p->sea[c] = 1; p->order[n++] = c; }
    }
    while (n) {
        const int c = p->order[--n]; filled[c] = p->h[c]; push(h, p->h[c], c);
        for (int k = 0; k < 8; k++) { const int o = clampi(c + near8[k], 0, PLAN_CELLS - 1); if (!p->sea[o] && p->h[o] <= -1) { p->sea[o] = 1; p->order[n++] = o; } }
    }
    while (h->n) {
        const item e = pop(h); const int c = e.cell; p->order[n++] = c;
        if (!inner(c)) continue;
        for (int k = 0; k < 8; k++) {
            const int o = c + near8[k];
            if (filled[o] > -1e8f) continue;
            p->down[o] = c; filled[o] = maxf(p->h[o], e.key + 1e-3f); push(h, filled[o], o);
        }
    }
    /* On real slopes water takes the steepest way, not the first found. The jitter breaks up straight parallel gullies. */
    for (int i = 0; i < n; i++) {
        const int c = p->order[i]; if (p->down[c] < 0 || !inner(c)) continue;
        float best = 0;
        for (int k = 0; k < 8; k++) {
            const int o = c + near8[k]; const float s = (filled[c] - filled[o]) / len8[k] * (0.55f + (float)(hash_u32((u32)(o * 8 + k)) & 1023) * (0.9f / 1023));
            if (s > best) { best = s; p->down[c] = o; }
        }
    }
    for (int c = 0; c < PLAN_CELLS; c++) p->area[c] = 1;
    for (int i = n - 1; i >= 0; i--) { const int c = p->order[i]; if (p->down[c] >= 0) p->area[p->down[c]] += p->area[c]; }
}
/* `filled` drops strictly along `down`, so `order` stays valid: receivers always have a lower filled height. */
static void erode(world_plan *p, heap *h, float *filled, const float *rough, int rounds) {
    static const float soft[BIOME_COUNT] = { 0.05f, 0.12f, 0.55f, 1, 0.05f, 0.12f };
    for (int r = 0; r < rounds; r++) {
        drain(p, h, filled);
        for (int i = 0; i < PLAN_CELLS; i++) {
            const int c = p->order[i], d = p->down[c]; if (d < 0 || rim(p, c)) continue;
            const float hard = soft[p->biome[c]] * (0.75f + 0.5f * rough[c]);
            const float f = hard * 0.031f * sqrtf(p->area[c]) / (1 + 0.004f * sqrtf(p->area[c]));
            if (p->h[c] > p->h[d]) p->h[c] = (p->h[c] + f * p->h[d]) / (1 + f);
        }
        /* Soil creep rounds the crests a little. */
        const int far_ = p->map == MAP_DRY ? PLAN_N - 11 : PLAN_N - 1;
        for (int z = 11; z < far_; z++) for (int x = 11; x < far_; x++) {
            const int c = z * PLAN_N + x;
            const float mean = (p->h[c - 1] + p->h[c + 1] + p->h[c - PLAN_N] + p->h[c + PLAN_N]) * 0.25f;
            p->h[c] += (mean - p->h[c]) * 0.035f * soft[p->biome[c]];
        }
    }
}

/* ---- rivers ---- */
static int smooth_line(path_point *v, int n, int rounds) {
    for (int r = 0; r < rounds; r++) {
        path_point last = v[0];
        for (int i = 1; i + 1 < n; i++) { const path_point c = v[i]; v[i].x = (last.x + 2 * c.x + v[i + 1].x) * 0.25f; v[i].z = (last.z + 2 * c.z + v[i + 1].z) * 0.25f; last = c; }
    }
    return n;
}
static void rivers(world_plan *p, u32 seed) {
    int *up = malloc(sizeof(int) * PLAN_CELLS);
    for (int c = 0; c < PLAN_CELLS; c++) up[c] = -1;
    for (int i = 0; i < PLAN_CELLS; i++) { const int c = p->order[i], d = p->down[c]; if (d >= 0 && (up[d] < 0 || p->area[c] > p->area[up[d]])) up[d] = c; }
    int mouths[PLAN_MAX_RIVERS];
    const float least = 700;
    for (int r = 0; r < 2; r++) {         /* the region has two */
        float best = 900; int mouth = -1;
        for (int c = 0; c < PLAN_CELLS; c++) {
            const int d = p->down[c];
            if (d < 0 || p->sea[c] || !p->sea[d] || p->area[c] <= best) continue;
            int apart = 1; for (int k = 0; k < r; k++) apart &= hypotf(pos_x(c) - pos_x(mouths[k]), pos_z(c) - pos_z(mouths[k])) > least;
            if (apart) { best = p->area[c]; mouth = c; }
        }
        if (mouth < 0) break;
        path_point *v = p->river_points[r]; int n = 0;
        /* Out into the sea first, then upstream. */
        int sea[6], m = 0; for (int c = p->down[mouth]; c >= 0 && m < 6; c = p->down[c]) sea[m++] = c;
        while (m) { const int c = sea[--m]; v[n++] = (path_point){ pos_x(c), pos_z(c), 9, -2.6f }; }
        for (int c = mouth; c >= 0 && n < PLAN_RIVER_POINTS && p->area[c] > 160; c = up[c]) {
            const float bend = 9;
            v[n] = (path_point){ pos_x(c) + bend * noise2(pos_x(c) / 90, pos_z(c) / 90, seed), pos_z(c) + bend * noise2(pos_x(c) / 90, pos_z(c) / 90, seed + 1),
                                 clampf(0.045f * sqrtf(p->area[c]) * 1.6f, 1.5f, 8.5f), p->h[c] };
            n++;
        }
        /* The lower reach lies below sea level and holds water. Further up only a dry bed is left. */
        float bed = -2.6f;
        for (int i = 0; i < n; i++) { const float h = v[i].y; if (h > -2.5f) bed = maxf(bed, h - 1.6f - 15 * (1 - smoothf(14, 60, h))); v[i].y = bed; }
        smooth_line(v, n, 3);
        mouths[r] = mouth; p->river_count[r] = n; p->rivers = r + 1;
        /* Valleys. */
        for (int i = 0; i + 1 < n; i++) {
            const int cx = (int)((v[i].x + WORLD_HALF) / PLAN_STEP), cz = (int)((v[i].z + WORLD_HALF) / PLAN_STEP), reach = 18;
            for (int z = maxi(cz - reach, 0); z <= mini(cz + reach, PLAN_N - 1); z++) for (int x = maxi(cx - reach, 0); x <= mini(cx + reach, PLAN_N - 1); x++) {
                const int c = z * PLAN_N + x; float f;
                const float d = maxf(segment_distance(pos_x(c), pos_z(c), v + i, v + i + 1, &f) - 14, 0);
                const float floor_ = lerpf(v[i].y, v[i + 1].y, f) + 2.6f + d * 0.05f + d * d * 0.0011f;
                if (floor_ < p->h[c] && !rim(p, c)) p->h[c] = floor_;
            }
        }
    }
    free(up);
}

/* ---- the dry country: beds that run dry, and waterholes ---- */
static inline float rand_of(u32 seed, int n) { return (float)(hash_u32(seed + 7919u * (u32)n) >> 8) * (1 / 16777216.f); }
static float river_distance(const world_plan *p, float x, float z);
/* The cheapest way from the cell `head` down to one of the `source` cells: fairly straight, by low ground, uphill all the
 * way when walked from below, around what is steep and around the beds there are (floor_). Its cells from the source up. */
static int route(const world_plan *p, heap *h, float *cost, int *from, const u8 *source, const float *floor_, int head, u32 seed, int *line, int max) {
    h->n = 0;
    for (int c = 0; c < PLAN_CELLS; c++) { cost[c] = 1e9f; from[c] = -1; if (source[c]) { cost[c] = 0; push(h, 0, c); } }
    while (h->n) {
        const item e = pop(h); const int c = e.cell;
        if (e.key > cost[c]) continue;
        if (c == head) break;
        if (!inner(c)) continue;
        for (int k = 0; k < 8; k++) {
            const int o = c + near8[k];
            if (source[o] || floor_[o] < 1e8f || rim(p, o)) continue;
            const float rise = p->h[o] - p->h[c], grade = rise / (PLAN_STEP * len8[k]) * (1 / 0.3f);
            int beside = 0;         /* not along another bed */
            for (int j = 0; j < 8 && !beside; j++) beside = (floor_[o + near8[j] * 2] < 1e8f && !source[o + near8[j] * 2]) || (floor_[o + near8[j] * 4] < 1e8f && !source[o + near8[j] * 4]);
            /* It wanders: over even ground the cheapest way is a ruler's line */
            const float wander = clampf(1 + 1.4f * noise2(pos_x(o) / 260, pos_z(o) / 260, seed + 5) + 0.7f * noise2(pos_x(o) / 90, pos_z(o) / 90, seed + 6), 0.3f, 3);
            const float to = e.key + len8[k] * (wander + 0.02f * maxf(p->h[o], 0) + grade * grade + (p->zone[o] == ZONE_DUNES ? 2 : 0) + (p->zone[o] == ZONE_SPARE ? 3 : 0) + (beside ? 4 : 0))
                           + maxf(-rise, 0) * 2.5f + (p->h[o] < 0.3f ? 40 : 0);
            if (to < cost[o] && h->n < PLAN_CELLS * 8 - 1) { cost[o] = to; from[o] = c; push(h, to, o); }
        }
    }
    int n = 0;
    if (from[head] < 0) return 0;
    for (int c = head; c >= 0 && n < max; c = from[c]) line[n++] = c;
    for (int i = 0; i < n / 2; i++) { const int c = line[i]; line[i] = line[n - 1 - i]; line[n - 1 - i] = c; }
    return n;
}
/* The lowest dry cell near a place that no bed has taken: where a bed begins */
static int head_at(const world_plan *p, const float *floor_, float x, float z) {
    const int cx = clampi((int)((x + WORLD_HALF) / PLAN_STEP + 0.5f), 30, PLAN_N - 31), cz = clampi((int)((z + WORLD_HALF) / PLAN_STEP + 0.5f), 30, PLAN_N - 31);
    int best = -1;
    for (int j = -5; j <= 5; j++) for (int i = -5; i <= 5; i++) { const int c = (cz + j) * PLAN_N + cx + i; if (p->h[c] > 1 && floor_[c] > 1e8f && !p->sea[c] && (best < 0 || p->h[c] < p->h[best])) best = c; }
    return best;
}
/* A bed along `line`, from the lake or from the bed it joins up to its head. Where it comes to the lake it holds water for
 * 150 to 300 m. Above that its sandy floor lies a little over the water plane as long as the land is low, and dips under
 * it for a pool every 300 to 500 m. Higher up it lies a few metres under the land, never deeper than further down, and
 * comes up to the land at its head. at_x, at_z: where the bed that runs through a cell has its point. */
static void lay_bed(world_plan *p, const int *line, int count, float *floor_, float *at_x, float *at_z, u32 seed, int joins, float wide, float narrow) {
    const int r = p->rivers; path_point *v = p->river_points[r]; int n = 0, pool = 0, pools = 0, cell[PLAN_RIVER_POINTS];
    const float wet = joins ? 0 : 150 + 150 * rand_of(seed, r * 64);
    float far_ = 0, top = 0.35f, next = wet + 240 + 160 * rand_of(seed, r * 64 + 1);
    for (int i = 0; i < count && n < PLAN_RIVER_POINTS; i++) {
        const int c = line[i]; const float land = p->h[c];
        if (!i && joins) { cell[n] = -1; v[n++] = (path_point){ at_x[c], at_z[c], 3, floor_[c] }; top = maxf(top, floor_[c]); continue; }
        /* The corners of a way on the plan's grid rounded off, and then it winds */
        const int wide_ = mini(mini(i, count - 1 - i), 7); float x = 0, z = 0, sum = 0;
        for (int k = -wide_; k <= wide_; k++) { const float f = (float)(wide_ + 1 - abs(k)); x += f * pos_x(line[i + k]); z += f * pos_z(line[i + k]); sum += f; }
        x = x / sum + 9 * noise2(pos_x(c) / 90, pos_z(c) / 90, seed) + 26 * noise2(pos_x(c) / 230, pos_z(c) / 230, seed + 2);
        z = z / sum + 9 * noise2(pos_x(c) / 90, pos_z(c) / 90, seed + 1) + 26 * noise2(pos_x(c) / 230, pos_z(c) / 230, seed + 3);
        float w = lerpf(wide, narrow, (float)i / (float)count), y = -1.3f;
        cell[n] = c;
        if (p->sea[c]) { v[n++] = (path_point){ x, z, 7, floor_[c] = -1.6f }; continue; }
        if (n) far_ += hypotf(x - v[n - 1].x, z - v[n - 1].z);
        if (far_ >= wet) {
            const float want = maxf(minf(0.45f + (far_ - wet) * 0.0007f, 1.4f), land - 6 + 2.5f * smoothf(8, 20, land));
            y = maxf(minf(maxf(want, top), land - 0.5f), 0.35f); top = maxf(top, y);       /* down into a hollow with the ground */
            y = maxf(y, lerpf(y, land - 0.3f, smoothf((float)count - 10, (float)count - 1, (float)i)));
            if (far_ >= next && want < 1.5f && land < 7) { pool = 2; next = far_ + 300 + 200 * rand_of(seed, r * 64 + 2 + ++pools); }
            if (pool) { pool--; y = -1.7f; w = maxf(w, 5) * 1.6f; }
        }
        v[n++] = (path_point){ x, z, w, floor_[c] = y };
    }
    smooth_line(v, n, 3);
    for (int i = 0; i < n; i++) if (cell[i] >= 0) { at_x[cell[i]] = v[i].x; at_z[cell[i]] = v[i].z; }
    p->river_count[r] = n; p->rivers = r + 1;
}
/* Wadis, laid out from chosen heads: three to five main beds, each from its side down to the lake (dry_land), and one to
 * three side arms to each that come in from further up at a narrow angle, as water does. */
static void wadis(world_plan *p, heap *h, u32 seed) {
    const dry_land *l = &p->land;
    float *cost = malloc(sizeof(float) * PLAN_CELLS * 4), *floor_ = cost + PLAN_CELLS, *at_x = floor_ + PLAN_CELLS, *at_z = at_x + PLAN_CELLS;   /* floor_: the bed that runs through a cell */
    int *from = malloc(sizeof(int) * PLAN_CELLS), line[PLAN_RIVER_POINTS], trunk[PLAN_RIVER_POINTS];
    u8 *source = malloc(PLAN_CELLS);
    for (int c = 0; c < PLAN_CELLS; c++) floor_[c] = 1e9f;
    for (int k = 0; k < l->beds && p->rivers < PLAN_MAX_RIVERS; k++) {
        float far_ = k == 0 ? hypotf(l->hill_x - l->lake_x, l->hill_z - l->lake_z) - 90 : k == 1 ? hypotf(l->mesa_x - l->lake_x, l->mesa_z - l->lake_z)
                   : k == 2 ? hypotf(l->ridge_x - l->lake_x, l->ridge_z - l->lake_z) - 40 : 1150 + 350 * rand_of(seed, 900 + k);
        far_ = maxf(far_, l->plain * 1.3f);
        while (far_ > 500 && maxf(fabsf(l->lake_x + l->bed_c[k] * far_), fabsf(l->lake_z + l->bed_s[k] * far_)) > WORLD_HALF - 450) far_ -= 40;
        const int head = head_at(p, floor_, l->lake_x + l->bed_c[k] * far_, l->lake_z + l->bed_s[k] * far_);
        if (head < 0) continue;
        memcpy(source, p->sea, PLAN_CELLS);
        const int count = route(p, h, cost, from, source, floor_, head, seed, trunk, PLAN_RIVER_POINTS);
        if (count < 20) continue;
        lay_bed(p, trunk, count, floor_, at_x, at_z, seed, 0, 7, 3.5f);
        int dry = 0; while (dry < count && floor_[trunk[dry]] < 0.3f) dry++;
        const int arms = 1 + (int)(rand_of(seed, 940 + k) * 2.999f);
        for (int a = 0; a < arms && p->rivers < PLAN_MAX_RIVERS && count - dry > 18; a++) {
            /* It joins at q, and begins further up and off to one side */
            const int q = dry + 3 + (int)((float)(count - dry - 16) * ((float)a + 0.8f * rand_of(seed, 960 + k * 8 + a)) / (float)arms);
            const float tx = pos_x(trunk[mini(q + 5, count - 1)]) - pos_x(trunk[q - 3]), tz = pos_z(trunk[mini(q + 5, count - 1)]) - pos_z(trunk[q - 3]), len = maxf(hypotf(tx, tz), 1);
            for (int tries = 0; tries < 2; tries++) {
                const float turn = ((a + k + tries) & 1 ? 1.f : -1.f) * (0.55f + 0.45f * rand_of(seed, 1000 + k * 8 + a)), reach = 450 + 350 * rand_of(seed, 1100 + k * 8 + a);
                const float x = clampf(pos_x(trunk[q]) + (tx * cosf(turn) - tz * sinf(turn)) / len * reach, 450 - WORLD_HALF, WORLD_HALF - 450);
                const float z = clampf(pos_z(trunk[q]) + (tx * sinf(turn) + tz * cosf(turn)) / len * reach, 450 - WORLD_HALF, WORLD_HALF - 450);
                const int arm = river_distance(p, x, z) < 220 ? -1 : head_at(p, floor_, x, z);
                if (arm < 0) continue;
                memset(source, 0, PLAN_CELLS);
                for (int i = q - 1; i <= q + 1; i++) source[trunk[i]] = floor_[trunk[i]] > 0.3f && floor_[trunk[i]] < 1e8f;
                const int more = route(p, h, cost, from, source, floor_, arm, seed, line, PLAN_RIVER_POINTS);
                if (more < 12) continue;
                lay_bed(p, line, more, floor_, at_x, at_z, seed, 1, 4.5f, 2.5f);
                break;
            }
        }
    }
    free(cost); free(from); free(source);
}
static float river_distance(const world_plan *p, float x, float z);
static float water_distance(const world_plan *p, float x, float z);
/* Metres to the nearest cell that holds 0, along the grid and its diagonals */
static void spread_plan(float *d) {
    const float side = PLAN_STEP, across = PLAN_STEP * 1.41421356f;
    for (int z = 0; z < PLAN_N; z++) for (int x = 0; x < PLAN_N; x++) {
        float *o = d + z * PLAN_N + x;
        if (x) *o = minf(*o, o[-1] + side);
        if (z) { *o = minf(*o, o[-PLAN_N] + side); if (x) *o = minf(*o, o[-PLAN_N - 1] + across); if (x < PLAN_N - 1) *o = minf(*o, o[-PLAN_N + 1] + across); }
    }
    for (int z = PLAN_N - 1; z >= 0; z--) for (int x = PLAN_N - 1; x >= 0; x--) {
        float *o = d + z * PLAN_N + x;
        if (x < PLAN_N - 1) *o = minf(*o, o[1] + side);
        if (z < PLAN_N - 1) { *o = minf(*o, o[PLAN_N] + side); if (x < PLAN_N - 1) *o = minf(*o, o[PLAN_N + 1] + across); if (x) *o = minf(*o, o[PLAN_N - 1] + across); }
    }
}
static int cell_xz(float x, float z) { return clampi((int)((z + WORLD_HALF) / PLAN_STEP + 0.5f), 0, PLAN_N - 1) * PLAN_N + clampi((int)((x + WORLD_HALF) / PLAN_STEP + 0.5f), 0, PLAN_N - 1); }
/* A waterhole of radius w fits here: low level ground all around, off the lake and the beds (`bed`: metres to the nearest) */
static int pan_fits(const world_plan *p, const float *bed, int c, float w) {
    const dry_land *l = &p->land;
    if (p->zone[c] != ZONE_PLAIN || border(c) < 400 || bed[c] < 95 + w || hypotf(pos_x(c) - l->lake_x, pos_z(c) - l->lake_z) - l->lake_r * 1.45f < 150 + w) return 0;
    float top = p->h[c];
    for (int i = 0; i < 8; i++) top = maxf(top, maxf(p->h[c + near8[i] * 3], w > 26 ? p->h[c + near8[i] * 6] - 1.3f : 0));
    /* Gen 1 has hills that may begin right behind it: not in a hollow between them */
    if (p->gen >= 1 && p->h[c - 5] + p->h[c + 5] + p->h[c - 5 * PLAN_N] + p->h[c + 5 * PLAN_N] > 4 * 6.f) return 0;
    return top <= 5.2f;
}
static float pan_gap(const world_plan *p, float x, float z, float w) {
    float best = 1e9f;
    for (int i = 0; i < p->pan_count; i++) best = minf(best, hypotf(x - p->pans[i].x, z - p->pans[i].z) - p->pans[i].w - w);
    return best;
}
/* No deeper than its width allows: the bank stays under 12 degrees (dig_pans) */
static void pan_add(world_plan *p, float *water, float x, float z, float w, float deep) {
    p->pans[p->pan_count++] = (path_point){ x, z, w, -minf(deep, sqrtf(0.64f + 0.04f * w * w) - 0.8f) };
    for (int c = 0; c < PLAN_CELLS; c++) water[c] = minf(water[c], hypotf(pos_x(c) - x, pos_z(c) - z) - w);
}
/* Waterholes on the plain, off the lake and the beds, and no pattern: two or three large ones of 60 to 80 m where water is
 * furthest, then small ones wherever they fall, half of them in pairs, and then only as many more as it takes that no place
 * on the plain is further than 300 m from water. Stretches of the plain stay bare. */
static void pans(world_plan *p, rng *r) {
    float *bed = malloc(sizeof(float) * PLAN_CELLS * 2), *water = bed + PLAN_CELLS;
    for (int c = 0; c < PLAN_CELLS; c++) { bed[c] = 1e9f; water[c] = p->sea[c] ? 0 : 1e9f; }
    for (int k = 0; k < p->rivers; k++) for (int i = 0; i < p->river_count[k]; i++) {
        const path_point *v = p->river_points[k] + i; const int c = cell_xz(v->x, v->z);
        bed[c] = 0; if (v->y < 0) water[c] = 0;
    }
    spread_plan(bed); spread_plan(water);
    const int large = 2 + (int)rng_below(r, 2), small = 3 + (int)rng_below(r, 3);
    for (int n = 0; n < large + small && p->pan_count < PLAN_MAX_PANS - 1; n++) {
        const u32 round = rng_u32(r); const float size = rng_f(r), deep = rng_f(r), twin = rng_f(r), turn = rng_range(r, 0, 2 * PI_F), size2 = rng_f(r);
        const int big = n < large; const float w = big ? 30 + 10 * size : 9.5f + 6 * size;
        float best = -1; int at = -1;
        for (int c = 0; c < PLAN_CELLS; c++) {
            if (!pan_fits(p, bed, c, w) || pan_gap(p, pos_x(c), pos_z(c), w) < (big ? 260 : 150)) continue;
            const float score = big ? minf(water[c], 900) + 60 * rand_of(round, c) : rand_of(round, c);
            if (score > best) { best = score; at = c; }
        }
        if (at < 0) continue;
        pan_add(p, water, pos_x(at), pos_z(at), w, big ? 1.8f + 0.7f * deep : 1.2f + 0.9f * deep);
        if (big || twin > 0.55f) continue;
        /* a second small one beside it */
        const float w2 = 9.5f + 3 * size2, far_ = w + w2 + 24 + 25 * twin, x = pos_x(at) + cosf(turn) * far_, z = pos_z(at) + sinf(turn) * far_;
        if (pan_fits(p, bed, cell_xz(x, z), w2)) pan_add(p, water, x, z, w2, 1.2f + 0.5f * deep);
    }
    while (p->pan_count < PLAN_MAX_PANS) {
        float far_ = 300; int worst = -1;
        for (int c = 0; c < PLAN_CELLS; c++) if (p->h[c] > 0.3f && p->h[c] < 5.5f && !p->sea[c] && water[c] > far_) { far_ = water[c]; worst = c; }
        if (worst < 0) break;
        const float size = rng_f(r), deep = rng_f(r), w = 11 + 11 * size;
        float best = 1e9f; int at = -1;
        for (int c = 0; c < PLAN_CELLS; c++) {
            const float away = hypotf(pos_x(c) - pos_x(worst), pos_z(c) - pos_z(worst));
            if (away > 290 || !pan_fits(p, bed, c, w) || pan_gap(p, pos_x(c), pos_z(c), w) < 150) continue;
            const float score = maxf(away, 120) - 0.2f * minf(water[c], 600);      /* near that place, and itself far from water */
            if (score < best) { best = score; at = c; }
        }
        if (at >= 0) pan_add(p, water, pos_x(at), pos_z(at), w, 1.2f + 1.3f * size * deep);
        else for (int c = 0; c < PLAN_CELLS; c++) if (hypotf(pos_x(c) - pos_x(worst), pos_z(c) - pos_z(worst)) < 200) water[c] = 0;      /* no room there: let it be */
    }
    free(bed);
}

/* ---- points of interest ---- */
static int cell_at(vec3 v) { return (int)((v.z + WORLD_HALF) / PLAN_STEP + 0.5f) * PLAN_N + (int)((v.x + WORLD_HALF) / PLAN_STEP + 0.5f); }
static float steepness(const world_plan *p, int c, float radius) {
    const int r = maxi(1, (int)(radius / PLAN_STEP + 0.5f)), x = c % PLAN_N, z = c / PLAN_N;
    float lo = 1e9f, hi = -1e9f;
    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
        if (i * i + j * j > r * r + 1) continue;
        const float h = p->h[clampi(z + j, 0, PLAN_N - 1) * PLAN_N + clampi(x + i, 0, PLAN_N - 1)];
        lo = minf(lo, h); hi = maxf(hi, h);
    }
    return (hi - lo) / (2 * radius);
}
static float river_distance(const world_plan *p, float x, float z) {
    float best = 1e9f, f;
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i + 1 < p->river_count[r]; i++) best = minf(best, segment_distance(x, z, p->river_points[r] + i, p->river_points[r] + i + 1, &f) - p->river_points[r][i].w);
    return best;
}
static float water_distance(const world_plan *p, float x, float z) {
    float best = 1e9f, f;
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i + 1 < p->river_count[r] && p->river_points[r][i].y < -1; i++) best = minf(best, segment_distance(x, z, p->river_points[r] + i, p->river_points[r] + i + 1, &f) - p->river_points[r][i].w);
    return best;
}
/* To the nearest lake, sea or river that holds water, as far as 200 m or so. */
static float open_water(const world_plan *p, int c) {
    float best = water_distance(p, pos_x(c), pos_z(c));
    for (int j = -12; j <= 12; j++) for (int i = -12; i <= 12; i++) {
        const int o = clampi(c / PLAN_N + j, 0, PLAN_N - 1) * PLAN_N + clampi(c % PLAN_N + i, 0, PLAN_N - 1);
        if (p->h[o] < -2.2f) best = minf(best, PLAN_STEP * sqrtf((float)(i * i + j * j)) - 8);
    }
    return best;
}
/* The dry country: to the edge of the lake, as far as 190 m or so */
static float lake_edge(const world_plan *p, int c) {
    float best = 1e9f;
    for (int j = -12; j <= 12; j++) for (int i = -12; i <= 12; i++) {
        const int o = clampi(c / PLAN_N + j, 0, PLAN_N - 1) * PLAN_N + clampi(c % PLAN_N + i, 0, PLAN_N - 1);
        if (p->h[o] < -0.4f) best = minf(best, PLAN_STEP * sqrtf((float)(i * i + j * j)) - 8);
    }
    return best;
}
/* And to the edge of the nearest lake, waterhole or bed that holds water */
static float dry_water(const world_plan *p, int c) {
    const float x = pos_x(c), z = pos_z(c); float best = lake_edge(p, c), f;
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i + 1 < p->river_count[r]; i++) {
        const path_point *v = p->river_points[r] + i;
        if (v[0].y < 0 && v[1].y < 0) best = minf(best, segment_distance(x, z, v, v + 1, &f) - v->w - 3);
    }
    for (int i = 0; i < p->pan_count; i++) best = minf(best, hypotf(x - p->pans[i].x, z - p->pans[i].z) - p->pans[i].w);
    return best;
}
/* A few seeds have no water by the forest: the start gets a pond in the lowest spot nearby. */
static void dig_pond(world_plan *p, int start) {
    if (open_water(p, start) < 110) return;
    int low = start + 6;
    for (int k = 0; k < 16; k++) {
        const float a = (float)k * PI_F / 8; const int c = start + (int)roundf(6 * sinf(a)) * PLAN_N + (int)roundf(6 * cosf(a));
        if (p->h[c] < p->h[low]) low = c;
    }
    for (int j = -8; j <= 8; j++) for (int i = -8; i <= 8; i++) {
        const int c = low + j * PLAN_N + i; const float d = PLAN_STEP * sqrtf((float)(i * i + j * j));
        p->h[c] = minf(p->h[c], -4.5f + d * d * 0.0042f);
    }
}
static void place(world_plan *p, rng *r, poi_kind kind, biome b, int zones) {
    const float radius = poi_radius[kind]; const int dry = p->map == MAP_DRY; const dry_land *l = &p->land;
    float best = -1e9f; int at = -1;
    for (int attempt = 0; attempt < 4 && at < 0; attempt++) {
        const float apart = (kind == POI_DROWNED_BLOCK ? 205.f : 300.f) * (1 - 0.18f * (float)attempt);
        for (int k = 0; k < (kind == POI_START ? 6000 : 1200); k++) {
            const int c = (int)rng_below(r, PLAN_CELLS); const float jitter = rng_f(r);
            if (p->biome[c] != b || border(c) < 210 + radius * 0.5f) continue;
            const float h = p->h[c], x = pos_x(c), z = pos_z(c);
            if (kind == POI_DROWNED_BLOCK && !dry ? h < -1.8f || h > 2.6f : h < 0.8f) continue;
            /* The dry country: in the land it belongs to (any, when there is no room), and no yard reaches into the lake
             * or fills a waterhole. What the flood left stands by the lake's shore, dry */
            float lake = 1e9f;
            if (dry) {
                if (!(zones >> p->zone[c] & 1) && attempt < 3) continue;
                lake = kind == POI_DROWNED_BLOCK ? lake_edge(p, c) - radius - 18 : hypotf(x - l->lake_x, z - l->lake_z) - l->lake_r * 1.45f - radius;
                float pan = lake - 6; for (int i = 0; i < p->pan_count; i++) pan = minf(pan, hypotf(x - p->pans[i].x, z - p->pans[i].z) - p->pans[i].w - radius * 1.25f - 34);
                if (pan < 0) continue;
            }
            float gap = 1e9f;
            for (int i = 0; i < p->poi_count; i++) {
                /* Nobody starts next to those who live in the camps of the dry country */
                const float need = apart + (i != 0 ? 0 : kind == POI_CAMP ? dry * 240 : kind != POI_GAS_STATION ? 120 : 0);
                gap = minf(gap, hypotf(x - p->pois[i].pos.x, z - p->pois[i].pos.z) - need);
            }
            if (gap < 0) continue;
            const float steep = steepness(p, c, radius), river = river_distance(p, x, z);
            if (river < radius * 0.8f + 12) continue;
            float score = jitter * 0.6f - steep * 7 - maxf(steep - 0.25f, 0) * 30 - (p->purity[c] < 200 ? 0.6f : 0);
            switch (kind) {
            case POI_START: {
                if (dry) {      /* by the water, far enough that its yard leaves the bank alone */
                    const float water = dry_water(p, c);
                    if (water < 60 || water > (attempt < 2 ? 92 : 160)) continue;
                    score = jitter * 0.2f - steep * 9 - fabsf(water - 72) * 0.02f - maxf(h - 5, 0) * 0.3f;
                    break;
                }
                const float water = open_water(p, c);
                score = jitter * 0.2f - steep * 9 - fabsf(water - 55) * 0.03f - fabsf(x) * 0.0006f - maxf(h - 9, 0) * 0.12f + (p->purity[c] < 235 ? 0.5f : 0);
                break; }
            case POI_RADIO_TOWER: score += h * 0.012f; break;
            case POI_CLIMATE_STATION:
                if (dry) {      /* on the range, not on the lower back */
                    const float ex = x - l->hill_x, ez = z - l->hill_z, along = (ex * l->hill_c + ez * l->hill_s) / l->hill_len, across = (ez * l->hill_c - ex * l->hill_s) / 430;
                    if (along * along + across * across > 1) continue;
                }
                score += dry ? h * 0.02f : clampf(h, 0, 230) * 0.006f; break;
            case POI_BUNKER: score += minf(steep, 0.15f) * 7; break;
            case POI_DROWNED_BLOCK: if (dry) score -= minf(lake, 600) * 0.02f; break;
            case POI_FACTORY: if (dry && p->zone[c] == ZONE_PLAIN && (zones >> ZONE_PLAIN & 1)) score += 0.5f; break;      /* on the plain if one fits there */
            default: break;
            }
            score += minf(gap, 250) * 0.002f;
            if (score > best) { best = score; at = c; }
        }
    }
    if (at < 0) return;
    p->pois[p->poi_count++] = (poi){ .kind = (u8)kind, .biome = (u8)b, .radius = radius, .pos = v3(pos_x(at), p->h[at], pos_z(at)) };
}
static void choose_pois(world_plan *p, rng *r) {
    static const u8 list[][2] = {
        { POI_START, BIOME_FOREST }, { POI_CLIMATE_STATION, BIOME_HIGHLAND },
        { POI_HOSPITAL, BIOME_COAST }, { POI_FACTORY, BIOME_COAST },
        { POI_DROWNED_BLOCK, BIOME_COAST }, { POI_DROWNED_BLOCK, BIOME_COAST }, { POI_DROWNED_BLOCK, BIOME_COAST }, { POI_DROWNED_BLOCK, BIOME_COAST },
        { POI_DROWNED_BLOCK, BIOME_COAST }, { POI_DROWNED_BLOCK, BIOME_COAST }, { POI_DROWNED_BLOCK, BIOME_COAST },
        { POI_FACTORY, BIOME_DESERT }, { POI_BUNKER, BIOME_DESERT }, { POI_RADIO_TOWER, BIOME_DESERT }, { POI_GAS_STATION, BIOME_DESERT },
        { POI_CRASH_SITE, BIOME_DESERT }, { POI_GAS_STATION, BIOME_DESERT }, { POI_CAMP, BIOME_DESERT },
        { POI_HOSPITAL, BIOME_FOREST }, { POI_FACTORY, BIOME_FOREST }, { POI_BUNKER, BIOME_FOREST }, { POI_RADIO_TOWER, BIOME_FOREST },
        { POI_GAS_STATION, BIOME_FOREST }, { POI_GAS_STATION, BIOME_FOREST }, { POI_CAMP, BIOME_FOREST }, { POI_CAMP, BIOME_FOREST },
        { POI_BUNKER, BIOME_HIGHLAND }, { POI_RADIO_TOWER, BIOME_HIGHLAND }, { POI_CRASH_SITE, BIOME_HIGHLAND }, { POI_CAMP, BIOME_HIGHLAND },
        { POI_CRASH_SITE, BIOME_MARSH }, { POI_BUNKER, BIOME_MARSH }, { POI_CAMP, BIOME_MARSH }, { POI_DROWNED_BLOCK, BIOME_MARSH },
    };
    /* The dry country: every kind, each in the lands that suit it, so that every land is worth the way. Of the drowned
     * town two blocks, by the lake */
    enum { P = 1 << ZONE_PLAIN, D = 1 << ZONE_DUNES, M = 1 << ZONE_MESA, H = 1 << ZONE_HILLS, B = 1 << ZONE_BETWEEN };
    static const u8 dry[][2] = {
        { POI_START, P }, { POI_CLIMATE_STATION, H }, { POI_DROWNED_BLOCK, P }, { POI_DROWNED_BLOCK, P }, { POI_HOSPITAL, P }, { POI_FACTORY, P | B },
        { POI_BUNKER, M }, { POI_RADIO_TOWER, H }, { POI_CRASH_SITE, D }, { POI_GAS_STATION, P | B }, { POI_CAMP, B },
        { POI_FACTORY, B }, { POI_BUNKER, M }, { POI_RADIO_TOWER, B | M }, { POI_GAS_STATION, B }, { POI_CAMP, D | B }, { POI_CRASH_SITE, D }, { POI_HOSPITAL, B },
        { POI_GAS_STATION, B | M }, { POI_GAS_STATION, P | B }, { POI_CAMP, M | B }, { POI_CAMP, H | B }, { POI_BUNKER, H | B }, { POI_RADIO_TOWER, B },
        { POI_CRASH_SITE, B | H }, { POI_CAMP, P | B }, { POI_FACTORY, B | D }, { POI_BUNKER, B } };
    const int country = p->map == MAP_DRY;
    for (size_t i = 0; i < (country ? COUNT(dry) : COUNT(list)); i++) {
        const int n = p->poi_count; const poi_kind kind = (poi_kind)(country ? dry[i][0] : list[i][0]);
        place(p, r, kind, country ? BIOME_SAVANNA : (biome)list[i][1], country ? dry[i][1] : 0);
        if (i < 2 && p->poi_count == n) die("world seed %llu has no room for %s", (unsigned long long)p->seed, poi_names[kind]);
        if (i == 0 && !country) dig_pond(p, cell_at(p->pois[0].pos));
    }
}

/* ---- roads ---- */

static float road_nearest(const world_plan *p, float x, float z, path_point *out) {
    float best = 1e9f;
    for (int r = 0; r < p->road_count; r++) for (int i = 0; i + 1 < p->roads[r].count; i++) {
        const path_point *a = p->points + p->roads[r].first + i; float f;
        const float d = segment_distance(x, z, a, a + 1, &f);
        if (d < best) { best = d; *out = (path_point){ lerpf(a[0].x, a[1].x, f), lerpf(a[0].z, a[1].z, f), 0, 0 }; }
    }
    return best;
}
static void add_road(world_plan *p, const int *cells, int n, poi *target) {
    if (p->road_count == PLAN_MAX_ROADS || p->point_count + n + 2 > PLAN_MAX_POINTS) return;
    path_point *v = p->points + p->point_count; int m = 0;
    for (int i = 0; i < n; i++) v[m++] = (path_point){ pos_x(cells[i]), pos_z(cells[i]), 0, 0 };
    path_point join;
    if (road_nearest(p, v[0].x, v[0].z, &join) < 60) v[0] = join;
    smooth_line(v, m, 5);
    /* Straight across the target's ground: that stretch is its main street. */
    int cut = m - 1;
    while (cut > 0 && hypotf(v[cut - 1].x - target->pos.x, v[cut - 1].z - target->pos.z) < target->radius) cut--;
    const path_point gate = v[maxi(cut - 1, 0)];
    target->yaw = atan2f(gate.x - target->pos.x, gate.z - target->pos.z);
    m = maxi(cut, 1);
    v[m++] = (path_point){ target->pos.x, target->pos.z, 0, 0 };
    p->roads[p->road_count++] = (path){ p->point_count, m }; p->point_count += m;
}
static void build_roads(world_plan *p, heap *h) {
    float *cost = malloc(sizeof(float) * PLAN_CELLS), *enter = malloc(sizeof(float) * PLAN_CELLS); int *from = malloc(sizeof(int) * PLAN_CELLS), *cells = malloc(sizeof(int) * PLAN_CELLS);
    u8 *goal = calloc(PLAN_CELLS, 1), *slow = calloc(PLAN_CELLS, 1);
    for (int i = 0; i < p->poi_count; i++) {
        const int c = cell_at(p->pois[i].pos), k = (int)(p->pois[i].radius / PLAN_STEP) + 1;
        goal[c] = (u8)(i + 1);
        for (int z = -k; z <= k; z++) for (int x = -k; x <= k; x++) if (x * x + z * z <= k * k) slow[c + z * PLAN_N + x] = 1;
    }
    for (int c = 0; c < PLAN_CELLS; c++) {
        enter[c] = border(c) < 170 ? 1e6f : 1;
        if (p->h[c] < 0) enter[c] += 1 + minf(-p->h[c], 6) * 2.5f;
        if (slow[c]) enter[c] += 2.5f;
    }
    for (int r = 0; r < p->rivers; r++) for (int i = 0; i < p->river_count[r]; i++) {
        const path_point *v = p->river_points[r] + i;
        const int c = (int)((v->z + WORLD_HALF) / PLAN_STEP + 0.5f) * PLAN_N + (int)((v->x + WORLD_HALF) / PLAN_STEP + 0.5f);
        enter[c] = maxf(enter[c], 9); if (inner(c)) { enter[c + 1] = maxf(enter[c + 1], 5); enter[c - 1] = maxf(enter[c - 1], 5); enter[c + PLAN_N] = maxf(enter[c + PLAN_N], 5); enter[c - PLAN_N] = maxf(enter[c - PLAN_N], 5); }
        if (p->map == MAP_DRY && v->y < 0 && inner(c)) enter[c] = enter[c + 1] = enter[c - 1] = enter[c + PLAN_N] = enter[c - PLAN_N] = 60;   /* a ford where the bed is dry */
    }
    /* The dry country: no road through the lake or a waterhole. And where every way is as flat as the next, a road
     * would run dead straight: ground that looks firmer here and softer there makes it wander */
    if (p->map == MAP_DRY) for (int c = 0; c < PLAN_CELLS; c++) {
        enter[c] *= clampf(1 + 1.5f * noise2(pos_x(c) / 240, pos_z(c) / 240, (u32)p->seed + 77) + 0.8f * noise2(pos_x(c) / 80, pos_z(c) / 80, (u32)p->seed + 78), 0.35f, 3);
        if (p->h[c] < 0.3f) enter[c] += 200;
        for (int i = 0; i < p->pan_count; i++) if (hypotf(pos_x(c) - p->pans[i].x, pos_z(c) - p->pans[i].z) < p->pans[i].w + 45) enter[c] += 60;
    }
    /* One search grows from the whole network: a finished road re-enters it as new sources. */
    const int first = cell_at(p->pois[0].pos);
    for (int c = 0; c < PLAN_CELLS; c++) cost[c] = 1e9f, from[c] = -1;
    h->n = 0; cost[first] = 0; goal[first] = 0; push(h, 0, first);
    for (int left = p->poi_count - 1; left > 0; left--) {
        int found = -1;
        while (h->n) {
            const item e = pop(h); if (e.key > cost[e.cell]) continue;
            if (goal[e.cell]) { found = e.cell; break; }
            if (!inner(e.cell)) continue;
            for (int k = 0; k < 8; k++) {
                const int o = e.cell + near8[k];
                const float grade = fabsf(p->h[o] - p->h[e.cell]) / (PLAN_STEP * len8[k]), s = grade * (1 / 0.11f);
                const float to = e.key + len8[k] * (enter[o] + s * s);
                if (to < cost[o] && h->n < PLAN_CELLS * 8 - 1) { cost[o] = to; from[o] = e.cell; push(h, to, o); }
            }
        }
        if (found < 0) break;
        int n = 0; for (int c = found; c >= 0; c = from[c]) cells[n++] = c;
        for (int i = 0; i < n / 2; i++) { const int c = cells[i]; cells[i] = cells[n - 1 - i]; cells[n - 1 - i] = c; }
        add_road(p, cells, n, p->pois + goal[found] - 1);
        goal[found] = 0;
        for (int i = 0; i < n; i++) { cost[cells[i]] = 0; from[cells[i]] = -1; push(h, 0, cells[i]); }
    }
    /* The start is where the first road leaves. */
    if (p->road_count) { const path_point *v = p->points + p->roads[0].first + mini(3, p->roads[0].count - 1); p->pois[0].yaw = atan2f(v->x - p->pois[0].pos.x, v->z - p->pois[0].pos.z); }
    free(cost); free(enter); free(from); free(cells); free(goal); free(slow);
}

world_plan *plan_create(u64 seed, world_map map, int gen) {
    world_plan *p = calloc(1, sizeof *p);
    heap h = { malloc(sizeof(item) * PLAN_CELLS * 8), 0 };
    float *filled = malloc(sizeof(float) * PLAN_CELLS), *rough = malloc(sizeof(float) * PLAN_CELLS);
    if (!p || !h.v || !filled || !rough) die("world plan: out of memory");
    p->seed = seed; p->map = map; p->gen = gen;
    rng r = rng_seed(seed ^ 0x9a7e5ull); const u32 s = rng_u32(&r);
    plan_macro(seed, map, gen, p->macro, p->biome, p->purity, p->zone);
    if (map == MAP_DRY) { p->land = plan_land(seed, gen); p->lake = cell_at(v3(p->land.lake_x, 0, p->land.lake_z)); }
    /* The rim (raise_rim) stands in the way of water here already. */
    for (int c = 0; c < PLAN_CELLS; c++) p->macro[c] += 90 * (1 - smoothf(48, 170, (float)rim_cells(p, c) * PLAN_STEP)) * smoothf(-9, -1, p->macro[c]);
    memcpy(p->h, p->macro, sizeof p->h);
    for (int c = 0; c < PLAN_CELLS; c++) rough[c] = clampf(0.5f + 0.7f * noise2(pos_x(c) / 60, pos_z(c) / 60, s), 0, 1);
    if (map == MAP_DRY) {      /* nothing here is worn down on the plan: its shapes are finer than the plan's cells */
        drain(p, &h, filled);
        wadis(p, &h, s + 9);
        pans(p, &r);
    } else {
        erode(p, &h, filled, rough, 9);
        rivers(p, s + 9);
        erode(p, &h, filled, rough, 2);
    }
    for (int c = 0; c < PLAN_CELLS; c++) p->h[c] = lerpf(p->macro[c], p->h[c], smoothf(10, 22, (float)rim_cells(p, c)));
    choose_pois(p, &r);
    build_roads(p, &h);
    free(h.v); free(filled); free(rough);
    return p;
}
