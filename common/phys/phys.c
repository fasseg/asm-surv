/* Broadphase grid, queries and the character controller. */
#include "phys/phys.h"
#include "world/caves.h"
#include <stdlib.h>

/* Grids of growing cell size. A body goes into the finest one whose cells are at least as big as the body, so it
 * touches at most 2 x 2 cells. The last level is one cell that takes everything else. */
enum { LEVELS = 4, BLOCK_CELLS = 16, BLOCKS = (TERRAIN_N - 1) / BLOCK_CELLS };
static const float level_size[LEVELS] = { 4, 16, 64, 4096 };
static const int level_dim[LEVELS] = { 1024, 256, 64, 1 }, level_first[LEVELS] = { 0, 1024 * 1024, 1024 * 1024 + 256 * 256, 1024 * 1024 + 256 * 256 + 64 * 64 };
enum { CELL_TOTAL = 1024 * 1024 + 256 * 256 + 64 * 64 + 1, FLAG_OPEN = 1 };
#define NO_LINK 0xffffffffu

/* Hot data beside each body: its bounds and rotation. */
typedef struct bounds { float lo[3], hi[3], s, c; } bounds;
typedef struct cells { u8 level, x1, z1, pad; u16 x0, z0; } cells;      /* x1, z1: 1 when it reaches into the next cell */

struct phys {
    const terrain *t;
    u32 free_head; int used;
    u32 heads[CELL_TOTAL];                 /* body * 4 + slot */
    float block_top[BLOCKS * BLOCKS];      /* highest sample per 32 m block, lets rays skip open air */
    phys_body bodies[PHYS_MAX_BODIES];
    bounds bounds[PHYS_MAX_BODIES];
    cells cells[PHYS_MAX_BODIES];
};

static inline int cell_index(int level, float v) { return clampi((int)floorf((v + WORLD_HALF) / level_size[level]), 0, level_dim[level] - 1); }
static inline u32 *cell_head(phys *p, int level, int x, int z) { return p->heads + level_first[level] + z * level_dim[level] + x; }

phys *phys_create(const terrain *t) {
    phys *p = calloc(1, sizeof *p);
    if (!p) return 0;
    p->t = t;
    memset(p->heads, 0xff, sizeof p->heads);
    for (u32 i = 0; i < PHYS_MAX_BODIES; i++) p->bodies[i].next[0] = i + 1 < PHYS_MAX_BODIES ? i + 1 : NO_LINK;
    for (int bz = 0; bz < BLOCKS; bz++) for (int bx = 0; bx < BLOCKS; bx++) {
        float top = -1e9f;
        for (int z = 0; z <= BLOCK_CELLS; z++) for (int x = 0; x <= BLOCK_CELLS; x++) top = maxf(top, t->height[(bz * BLOCK_CELLS + z) * TERRAIN_N + bx * BLOCK_CELLS + x]);
        p->block_top[bz * BLOCKS + bx] = top;
    }
    return p;
}
void phys_destroy(phys *p) { free(p); }

static void link_body(phys *p, u32 id) {
    phys_body *b = p->bodies + id; bounds *e = p->bounds + id;
    e->s = sinf(b->yaw); e->c = cosf(b->yaw); b->radius = 0;
    for (int k = 0; k < 3; k++) e->lo[k] = b->box_count ? 1e30f : (&b->pos.x)[k], e->hi[k] = b->box_count ? -1e30f : (&b->pos.x)[k];
    for (int i = 0; i < b->box_count; i++) {
        const vec3 q = v3_mul(b->boxes[i].center, b->scale), h = v3_mul(b->boxes[i].half, b->scale);
        const vec3 m = v3(b->pos.x + e->c * q.x + e->s * q.z, b->pos.y + q.y, b->pos.z - e->s * q.x + e->c * q.z);
        const vec3 r = v3(fabsf(e->c) * h.x + fabsf(e->s) * h.z, h.y, fabsf(e->s) * h.x + fabsf(e->c) * h.z);
        for (int k = 0; k < 3; k++) { e->lo[k] = minf(e->lo[k], (&m.x)[k] - (&r.x)[k]); e->hi[k] = maxf(e->hi[k], (&m.x)[k] + (&r.x)[k]); }
        b->radius = maxf(b->radius, v3_len(v3(fabsf(q.x) + h.x, fabsf(q.y) + h.y, fabsf(q.z) + h.z)));
    }
    const float size = maxf(e->hi[0] - e->lo[0], e->hi[2] - e->lo[2]);
    int l = 0; while (l < LEVELS - 1 && size > level_size[l]) l++;
    const int x0 = cell_index(l, e->lo[0]), z0 = cell_index(l, e->lo[2]), x1 = cell_index(l, e->hi[0]), z1 = cell_index(l, e->hi[2]);
    p->cells[id] = (cells){ (u8)l, (u8)(x1 > x0), (u8)(z1 > z0), 0, (u16)x0, (u16)z0 };
    for (int k = 0; k < 4; k++) {
        b->next[k] = NO_LINK;
        if ((k & 1 && x1 == x0) || (k & 2 && z1 == z0)) continue;
        u32 *head = cell_head(p, l, x0 + (k & 1), z0 + (k >> 1));
        b->next[k] = *head; *head = id * 4 + (u32)k;
    }
}
static void unlink_body(phys *p, u32 id) {
    const cells c = p->cells[id];
    for (int k = 0; k < 4; k++) {
        if ((k & 1 && !c.x1) || (k & 2 && !c.z1)) continue;
        u32 *at = cell_head(p, c.level, c.x0 + (k & 1), c.z0 + (k >> 1));
        while (*at != id * 4 + (u32)k) at = &p->bodies[*at >> 2].next[*at & 3];
        *at = p->bodies[id].next[k];
    }
}
static int alive(const phys *p, u32 id) { return id < PHYS_MAX_BODIES && p->bodies[id].kind != BODY_NONE; }

u32 phys_add(phys *p, body_kind kind, u32 owner, vec3 pos, float yaw, float scale, const box *boxes, int box_count) {
    const u32 id = p->free_head;
    if (id == NO_LINK || kind == BODY_NONE) return PHYS_NONE;
    phys_body *b = p->bodies + id;
    p->free_head = b->next[0]; p->used++;
    *b = (phys_body){ .pos = pos, .yaw = yaw, .scale = scale, .boxes = boxes, .box_count = (u16)box_count, .kind = (u8)kind, .owner = owner };
    link_body(p, id);
    return id;
}
void phys_remove(phys *p, u32 body) {
    if (!alive(p, body)) return;
    unlink_body(p, body);
    p->bodies[body] = (phys_body){ .next = { p->free_head } };
    p->free_head = body; p->used--;
}
void phys_move(phys *p, u32 body, vec3 pos, float yaw) {
    if (!alive(p, body)) return;
    unlink_body(p, body);
    p->bodies[body].pos = pos; p->bodies[body].yaw = yaw;
    link_body(p, body);
}
const phys_body *phys_get(const phys *p, u32 body) { return alive(p, body) ? p->bodies + body : 0; }
void phys_set_solid(phys *p, u32 body, int solid) {
    if (alive(p, body)) p->bodies[body].flags = (u8)(solid ? p->bodies[body].flags & ~FLAG_OPEN : p->bodies[body].flags | FLAG_OPEN);
}

/* ---- walking the grid over a rectangle: each body once ---- */
typedef struct walker { const phys *p; float lo[3], hi[3]; u32 kinds; int level, x0, x1, z0, z1, x, z; u32 link; } walker;
static void walk_level(walker *w) {
    w->x0 = cell_index(w->level, w->lo[0]); w->x1 = cell_index(w->level, w->hi[0]);
    w->z0 = cell_index(w->level, w->lo[2]); w->z1 = cell_index(w->level, w->hi[2]);
    w->x = w->x0; w->z = w->z0;
    w->link = w->p->heads[level_first[w->level] + w->z * level_dim[w->level] + w->x];
}
static walker walk(const phys *p, const float lo[3], const float hi[3], u32 kinds) {
    walker w = { .p = p, .lo = { lo[0], lo[1], lo[2] }, .hi = { hi[0], hi[1], hi[2] }, .kinds = kinds };
    walk_level(&w); return w;
}
static u32 walk_next(walker *w) {
    const phys *p = w->p;
    for (;;) {
        while (w->link != NO_LINK) {
            const u32 id = w->link >> 2; const phys_body *b = p->bodies + id; const bounds *e = p->bounds + id;
            const int slot = (int)(w->link & 3);
            w->link = b->next[slot];
            /* A body in several visited cells counts in the first of them only. */
            if ((slot & 1 && w->x > w->x0) || (slot & 2 && w->z > w->z0)) continue;
            if (!(w->kinds & BODY_BIT(b->kind))) continue;
            if (e->lo[0] > w->hi[0] || e->hi[0] < w->lo[0] || e->lo[2] > w->hi[2] || e->hi[2] < w->lo[2] || e->lo[1] > w->hi[1] || e->hi[1] < w->lo[1]) continue;
            return id;
        }
        if (++w->x > w->x1) {
            w->x = w->x0;
            if (++w->z > w->z1) { if (++w->level == LEVELS) return PHYS_NONE; walk_level(w); continue; }
        }
        w->link = p->heads[level_first[w->level] + w->z * level_dim[w->level] + w->x];
    }
}

/* A box in the world, relative to a nearby origin to keep precision far from the map's centre. */
typedef struct obb { float x, z, hx, hz, y0, y1, s, c; u32 body; } obb;
static inline obb obb_of(const phys_body *b, float s, float c, const box *q, vec3 origin) {
    const vec3 m = v3_mul(q->center, b->scale), h = v3_mul(q->half, b->scale);
    const float y = b->pos.y - origin.y + m.y;
    return (obb){ b->pos.x - origin.x + c * m.x + s * m.z, b->pos.z - origin.z - s * m.x + c * m.z, h.x, h.z, y - h.y, y + h.y, s, c, 0 };
}

/* ---- rays ---- */
static float terrain_ray(const phys *p, vec3 o, vec3 d, float max_t, vec3 *normal) {
    const terrain *t = p->t;
    const float gx = (o.x + WORLD_HALF) / TERRAIN_STEP, gz = (o.z + WORLD_HALF) / TERRAIN_STEP, dx = d.x / TERRAIN_STEP, dz = d.z / TERRAIN_STEP;
    int ix = (int)floorf(gx), iz = (int)floorf(gz);
    const int sx = dx > 0 ? 1 : -1, sz = dz > 0 ? 1 : -1;
    const float idx = dx != 0 ? 1 / dx : 1e30f, idz = dz != 0 ? 1 / dz : 1e30f;
    float at = 0;
    while (at < max_t) {
        /* Over open air skip whole blocks. */
        if (ix >= 0 && iz >= 0 && ix < TERRAIN_N - 1 && iz < TERRAIN_N - 1) {
            const int bx = ix / BLOCK_CELLS, bz = iz / BLOCK_CELLS;
            const float ox = dx != 0 ? ((float)((bx + (sx > 0)) * BLOCK_CELLS) - gx) * idx : 1e30f, oz = dz != 0 ? ((float)((bz + (sz > 0)) * BLOCK_CELLS) - gz) * idz : 1e30f;
            const float out = minf(minf(ox, oz), max_t);
            if (minf(o.y + d.y * at, o.y + d.y * out) > p->block_top[bz * BLOCKS + bx] + 0.01f) {
                if (out >= max_t) return -1;
                if (ox < oz) { ix = (bx + (sx > 0)) * BLOCK_CELLS - (sx < 0); iz = clampi((int)floorf(gz + dz * out), bz * BLOCK_CELLS, bz * BLOCK_CELLS + BLOCK_CELLS - 1); }
                else { iz = (bz + (sz > 0)) * BLOCK_CELLS - (sz < 0); ix = clampi((int)floorf(gx + dx * out), bx * BLOCK_CELLS, bx * BLOCK_CELLS + BLOCK_CELLS - 1); }
                at = maxf(out, at);
                continue;
            }
        }
        const float tx = dx != 0 ? ((float)(ix + (sx > 0)) - gx) * idx : 1e30f, tz = dz != 0 ? ((float)(iz + (sz > 0)) - gz) * idz : 1e30f;
        const float out = minf(minf(tx, tz), max_t);
        const int x0 = clampi(ix, 0, TERRAIN_N - 1), x1 = clampi(ix + 1, 0, TERRAIN_N - 1), z0 = clampi(iz, 0, TERRAIN_N - 1), z1 = clampi(iz + 1, 0, TERRAIN_N - 1);
        const float a = t->height[z0 * TERRAIN_N + x0], b = t->height[z0 * TERRAIN_N + x1], c = t->height[z1 * TERRAIN_N + x0], e = t->height[z1 * TERRAIN_N + x1];
        const float fx = gx - (float)ix, fz = gz - (float)iz;                  /* ray origin in cell units */
        /* The two triangles meet on fx + fz = 1. Each stretch of the ray lies above one plane. */
        const float sum = dx + dz, split = sum != 0 ? (1 - fx - fz) / sum : 1e30f;
        const int crosses = split > at && split < out;
        float from = at;
        for (int part = 0; part <= crosses; part++) {
            const float to = part == crosses ? out : split, mid = (from + to) * 0.5f;
            const int lower = fx + fz + sum * mid <= 1;
            const float px = lower ? b - a : e - c, pz = lower ? c - a : e - b, base = lower ? a : b + c - e;
            const float gap0 = o.y - base - px * fx - pz * fz, slope = d.y - px * dx - pz * dz;
            if (gap0 + slope * to < 0) {
                const float gap = gap0 + slope * from, hit = gap <= 0 ? from : clampf(-gap0 / slope, from, to);
                *normal = v3_norm(v3(-px, TERRAIN_STEP, -pz));
                return hit;
            }
            from = to;
        }
        at = maxf(out, at);
        if (tx < tz) ix += sx; else iz += sz;
        if (tx >= 1e30f && tz >= 1e30f) break;         /* straight up or down: one cell was all */
    }
    return -1;
}

/* The same with caves: where the surface runs through a cave's air there is none, and a ray that starts in a cave
 * goes on to where the air ends. Without a cave near the hit this is terrain_ray to the bit. */
static float ground_ray(const phys *p, vec3 o, vec3 d, float max_t, vec3 *normal) {
    float t = terrain_ray(p, o, d, max_t, normal);
    if (!p->t->cave_count) return t;
    /* From under the ground terrain_ray may get out into the open unseen: nothing started there before */
    if (t != 0 && cave_in(p->t, o) >= 0 && o.y < terrain_height(p->t, o.x, o.z)) t = 0;
    if (t < 0) return t;
    for (int pass = 0; pass < 8; pass++) {
        vec3 side;
        const float out = cave_through(p->t, o, d, t, max_t, &side);
        if (out <= t) return t;                        /* rock */
        if (out >= max_t) return -1;
        const vec3 at = v3_mad(o, d, out);
        if (at.y < terrain_height(p->t, at.x, at.z)) { *normal = side; return out; }   /* a wall of the cave */
        const float more = terrain_ray(p, at, d, max_t - out, normal);
        if (more < 0) return -1;
        t = out + more;
    }
    return t;
}

typedef struct ray { vec3 o, d; float inv[3]; } ray;
static inline int hits_bounds(const ray *r, const bounds *e, float max_t) {
    float t0 = 0, t1 = max_t;
    for (int k = 0; k < 3; k++) {
        const float a = (e->lo[k] - (&r->o.x)[k]) * r->inv[k], b = (e->hi[k] - (&r->o.x)[k]) * r->inv[k];
        t0 = maxf(t0, minf(a, b)); t1 = minf(t1, maxf(a, b));
    }
    return t0 <= t1 * 1.000001f + 1e-5f;
}
static void body_ray(const phys *p, const ray *r, u32 id, ray_hit *best) {
    const phys_body *b = p->bodies + id; const bounds *e = p->bounds + id;
    const vec3 q = v3_sub(r->o, b->pos);
    const float o[3] = { e->c * q.x - e->s * q.z, q.y, e->s * q.x + e->c * q.z }, d[3] = { e->c * r->d.x - e->s * r->d.z, r->d.y, e->s * r->d.x + e->c * r->d.z };
    float inv[3]; for (int k = 0; k < 3; k++) inv[k] = 1 / (fabsf(d[k]) > 1e-9f ? d[k] : copysignf(1e-9f, d[k]));
    for (int i = 0; i < b->box_count; i++) {
        const float *m = &b->boxes[i].center.x, *h = &b->boxes[i].half.x; float t0 = -1e30f, t1 = best->t; int axis = 0;
        for (int k = 0; k < 3; k++) {
            const float c = (m[k] * b->scale - o[k]) * inv[k], w = fabsf(h[k] * b->scale * inv[k]);
            if (c - w > t0) { t0 = c - w; axis = k; }
            t1 = minf(t1, c + w);
        }
        if (t0 > t1 || t1 < 0 || maxf(t0, 0) >= best->t) continue;
        float n[3] = { 0 };
        if (t0 >= 0) { n[axis] = d[axis] > 0 ? -1 : 1; best->normal = v3(e->c * n[0] + e->s * n[2], n[1], -e->s * n[0] + e->c * n[2]); }
        else best->normal = v3_mul(r->d, -1);          /* started inside */
        best->t = maxf(t0, 0); best->body = id; best->owner = b->owner; best->kind = (body_kind)b->kind;
    }
}
int phys_raycast(const phys *p, vec3 origin, vec3 dir, float max_t, u32 kinds, u32 ignore_body, ray_hit *out) {
    ray_hit best = { .t = max_t, .body = PHYS_NONE, .owner = PHYS_NONE, .kind = BODY_NONE };
    if (kinds & BODY_BIT(BODY_TERRAIN)) {
        const float t = ground_ray(p, origin, dir, max_t, &best.normal);
        if (t >= 0) best.t = t, best.kind = BODY_TERRAIN;
    }
    if (kinds & ~BODY_BIT(BODY_TERRAIN) && p->used) {
        ray r = { origin, dir, { 0 } };
        for (int k = 0; k < 3; k++) r.inv[k] = 1 / (fabsf((&dir.x)[k]) > 1e-9f ? (&dir.x)[k] : copysignf(1e-9f, (&dir.x)[k]));
        for (int l = LEVELS - 1; l >= 0; l--) {
            const float size = level_size[l]; const int dim = level_dim[l], sx = r.inv[0] > 0 ? 1 : -1, sz = r.inv[2] > 0 ? 1 : -1;
            const float gx = origin.x + WORLD_HALF, gz = origin.z + WORLD_HALF;
            int ix = (int)floorf(gx / size), iz = (int)floorf(gz / size), px = -1, pz = -1;
            for (;;) {
                /* Bodies beyond the edge live in the outermost cells, so cells are clamped rather than left. */
                const int cx = clampi(ix, 0, dim - 1), cz = clampi(iz, 0, dim - 1);
                if (cx != px || cz != pz) {
                    for (u32 link = p->heads[level_first[l] + cz * dim + cx]; link != NO_LINK; link = p->bodies[link >> 2].next[link & 3]) {
                        const u32 id = link >> 2;
                        if (id == ignore_body || !(kinds & BODY_BIT(p->bodies[id].kind)) || !hits_bounds(&r, p->bounds + id, best.t)) continue;
                        body_ray(p, &r, id, &best);
                    }
                    px = cx; pz = cz;
                }
                const float tx = ((float)(ix + (sx > 0)) * size - gx) * r.inv[0], tz = ((float)(iz + (sz > 0)) * size - gz) * r.inv[2];
                if (minf(tx, tz) >= best.t) break;
                if (tx < tz) ix += sx; else iz += sz;
            }
        }
    }
    if (best.kind == BODY_NONE) return 0;
    best.pos = v3_mad(origin, dir, best.t);
    if (out) *out = best;
    return 1;
}

/* ---- overlaps ---- */
static int separated(const obb *a, const obb *b) {
    if (a->y1 <= b->y0 || b->y1 <= a->y0) return 1;
    const float dx = b->x - a->x, dz = b->z - a->z;
    const float cc = fabsf(a->c * b->c + a->s * b->s), ss = fabsf(a->s * b->c - a->c * b->s);   /* of the angle between them */
    return fabsf(a->c * dx - a->s * dz) >= a->hx + b->hx * cc + b->hz * ss || fabsf(a->s * dx + a->c * dz) >= a->hz + b->hx * ss + b->hz * cc
        || fabsf(b->c * dx - b->s * dz) >= b->hx + a->hx * cc + a->hz * ss || fabsf(b->s * dx + b->c * dz) >= b->hz + a->hx * ss + a->hz * cc;
}
int phys_overlap(const phys *p, vec3 pos, float yaw, const box *boxes, int box_count, u32 kinds, float shrink, u32 *bodies, int max) {
    const phys_body self = { .pos = pos, .scale = 1 };
    const float s = sinf(yaw), c = cosf(yaw);
    int n = 0;
    for (int i = 0; i < box_count && n < max; i++) {
        obb a = obb_of(&self, s, c, boxes + i, pos);
        a.hx = maxf(a.hx - shrink, 0); a.hz = maxf(a.hz - shrink, 0); a.y0 += shrink; a.y1 -= shrink;
        if (a.y1 < a.y0) a.y0 = a.y1 = (a.y0 + a.y1) * 0.5f;
        const float rx = fabsf(c) * a.hx + fabsf(s) * a.hz, rz = fabsf(s) * a.hx + fabsf(c) * a.hz;
        walker w = walk(p, (float[3]){ pos.x + a.x - rx, pos.y + a.y0, pos.z + a.z - rz }, (float[3]){ pos.x + a.x + rx, pos.y + a.y1, pos.z + a.z + rz }, kinds);
        for (u32 id; n < max && (id = walk_next(&w)) != PHYS_NONE;) {
            const phys_body *b = p->bodies + id; int seen = 0;
            for (int k = 0; k < n && !seen; k++) seen = bodies[k] == id;
            for (int k = 0; k < b->box_count && !seen; k++) {
                const obb o = obb_of(b, p->bounds[id].s, p->bounds[id].c, b->boxes + k, pos);
                if (!separated(&a, &o)) { bodies[n++] = id; break; }
            }
        }
    }
    return n;
}
int phys_sphere(const phys *p, vec3 center, float radius, u32 kinds, u32 *bodies, int max) {
    walker w = walk(p, (float[3]){ center.x - radius, center.y - radius, center.z - radius }, (float[3]){ center.x + radius, center.y + radius, center.z + radius }, kinds);
    int n = 0;
    for (u32 id; n < max && (id = walk_next(&w)) != PHYS_NONE;) {
        const phys_body *b = p->bodies + id;
        int hit = !b->box_count && v3_dist(center, b->pos) <= radius;       /* a body without boxes counts as a point */
        for (int k = 0; k < b->box_count && !hit; k++) {
            const obb o = obb_of(b, p->bounds[id].s, p->bounds[id].c, b->boxes + k, center);
            const float ex = maxf(fabsf(o.c * o.x - o.s * o.z) - o.hx, 0), ez = maxf(fabsf(o.s * o.x + o.c * o.z) - o.hz, 0), ey = maxf(maxf(o.y0, -o.y1), 0);
            hit = ex * ex + ey * ey + ez * ez <= radius * radius;
        }
        if (hit) bodies[n++] = id;
    }
    return n;
}

/* ---- the character controller ----
 * The body is treated as an upright cylinder around the capsule. Boxes that end below the step height carry it, all
 * others push it sideways. So box edges never tip it off, and a wall never lifts it. */
enum { MOVE_BOXES = 512 };
#define WALK_NORMAL 0.6427876f    /* cos 50 degrees */
#define SKIN 0.001f
#define TOUCH 0.0005f              /* heads this far into a ceiling still count as below it */

typedef struct mover { const phys *p; vec3 origin; const obb *v; int n; float radius, height; } mover;

/* Distance from (x, z) to the box's outline seen from above, negative inside. The normal points away from the box. */
static inline float side_distance(const obb *o, float x, float z, float *nx, float *nz) {
    const float dx = x - o->x, dz = z - o->z, lx = o->c * dx - o->s * dz, lz = o->s * dx + o->c * dz;
    const float ex = fabsf(lx) - o->hx, ez = fabsf(lz) - o->hz; float ax, az, d;
    if (ex <= 0 && ez <= 0) { if (ex > ez) { d = ex; ax = copysignf(1, lx); az = 0; } else { d = ez; ax = 0; az = copysignf(1, lz); } }
    else {
        const float qx = maxf(ex, 0), qz = maxf(ez, 0);
        d = sqrtf(qx * qx + qz * qz); ax = copysignf(qx / d, lx); az = copysignf(qz / d, lz);
    }
    *nx = o->c * ax + o->s * az; *nz = -o->s * ax + o->c * az;
    return d;
}
static inline int near_circle(const obb *o, float x, float z, float r) {
    const float dx = x - o->x, dz = z - o->z;
    const float qx = maxf(fabsf(o->c * dx - o->s * dz) - o->hx, 0), qz = maxf(fabsf(o->s * dx + o->c * dz) - o->hz, 0);
    return qx * qx + qz * qz < r * r;
}

/* Pushes the cylinder at `feet` out of everything taller than `step`. 0 when it stays stuck or would have to go further than `most`. */
static int push_out(const mover *m, float *x, float *z, float feet, float step, float most, vec3 *vel, u8 *wall) {
    for (int round = 0; round < 8; round++) {
        float deepest = 1e-5f, nx = 0, nz = 0;
        for (int i = 0; i < m->n; i++) {
            const obb *o = m->v + i;
            if (o->y1 <= feet + step || o->y0 >= feet + m->height - TOUCH || !near_circle(o, *x, *z, m->radius)) continue;
            float ax, az; const float depth = m->radius - side_distance(o, *x, *z, &ax, &az);
            if (depth > deepest) { deepest = depth; nx = ax; nz = az; }
        }
        if (nx == 0 && nz == 0) return 1;
        if (deepest > most) return 0;
        *x += nx * (deepest + SKIN); *z += nz * (deepest + SKIN); *wall = 1;
        const float into = vel->x * nx + vel->z * nz;
        if (into < 0) vel->x -= nx * into, vel->z -= nz * into;
    }
    return 0;
}

typedef struct footing { float ground, ceiling; vec3 normal; u32 body; int steep; } footing;
static footing look_down(const mover *m, float x, float z, float feet, float step) {
    const float wx = m->origin.x + x, wz = m->origin.z + z;
    const terrain *t = m->p->t;
    /* In a cave the ground is its floor, and level */
    const float surface = terrain_height(t, wx, wz), land = t->cave_count ? cave_floor(t, v3(wx, m->origin.y + feet, wz), surface) : surface;
    footing f = { land - m->origin.y, 1e9f, land == surface ? terrain_normal(t, wx, wz) : v3(0, 1, 0), PHYS_NONE, 0 };
    f.steep = f.normal.y < WALK_NORMAL;
    for (int i = 0; i < m->n; i++) {
        const obb *o = m->v + i;
        if (!near_circle(o, x, z, m->radius)) continue;
        if (o->y1 <= feet + step) { if (o->y1 >= f.ground) f.ground = o->y1, f.normal = v3(0, 1, 0), f.body = o->body, f.steep = 0; }
        else if (o->y0 >= feet + m->height - TOUCH) f.ceiling = minf(f.ceiling, o->y0);   /* a wall it merely grazes is no ceiling */
    }
    return f;
}

/* Landing on a steep slope can turn a fall into sideways speed. No single step may outrun the collision test. */
static inline float stride(const mover *m, vec3 v, float h) {
    const float l = sqrtf(v.x * v.x + v.z * v.z) * h, most = m->radius * 0.5f;
    return l > most ? h * most / l : h;
}
/* One short step. Returns 0 when the way is blocked and nothing moved. */
static int advance(const mover *m, vec3 *pos, vec3 *vel, capsule_state *c, float step, float h, int was_grounded) {
    const float slack = 1e-4f;
    vec3 v = *vel; u8 wall = 0;
    float sh = stride(m, v, h), x = pos->x + v.x * sh, z = pos->z + v.z * sh;
    if (!push_out(m, &x, &z, pos->y, step, m->radius, &v, &wall)) return 0;
    footing f = look_down(m, x, z, pos->y, step);
    if (f.steep && f.body == PHYS_NONE && f.ground > pos->y + slack) {
        /* Too steep to climb: keep only the part of the motion along the contour. */
        const float l = sqrtf(f.normal.x * f.normal.x + f.normal.z * f.normal.z), nx = f.normal.x / l, nz = f.normal.z / l, into = v.x * nx + v.z * nz;
        if (into < 0) v.x -= nx * into, v.z -= nz * into;
        sh = stride(m, v, h); x = pos->x + v.x * sh + nx * 0.002f; z = pos->z + v.z * sh + nz * 0.002f; wall = 1;
        if (!push_out(m, &x, &z, pos->y, step, m->radius, &v, &wall)) return 0;
        f = look_down(m, x, z, pos->y, step);
        if (f.steep && f.body == PHYS_NONE && f.ground > pos->y + slack) return 0;
    }
    float y = pos->y + v.y * h;
    const int stick = was_grounded && v.y <= 0 && f.ground >= pos->y - step - 0.02f && !f.steep;   /* down stairs and slopes */
    int landed = 0;
    if (stick || y <= f.ground) { y = f.ground; landed = 1; }
    if (y + m->height > f.ceiling - TOUCH * 0.2f) {
        if (f.ground + m->height > f.ceiling + TOUCH * 0.2f) return 0;         /* no headroom up there */
        y = maxf(f.ceiling - m->height - TOUCH, f.ground); if (v.y > 0) v.y = 0;
    }
    c->grounded = 0;
    if (landed) {
        if (f.steep) {                                                          /* slides off */
            const float into = v3_dot(v, f.normal); if (into < 0) v = v3_mad(v, f.normal, -into);
        } else if (v.y <= 0) { v.y = 0; c->grounded = 1; }
        c->ground_normal = f.normal; c->ground_body = f.body;
    }
    c->touching_wall |= wall;
    *pos = v3(x, y, z); *vel = v;
    return 1;
}

/* Starting inside something, such as a wall just built there: go to the nearest free place. */
static void escape(const mover *m, vec3 *pos) {
    for (int i = 0; i < m->n; i++) {
        const obb *o = m->v + i;
        if (o->y0 >= pos->y + m->height - SKIN || o->y1 <= pos->y + SKIN || !near_circle(o, pos->x, pos->z, m->radius - SKIN)) continue;
        vec3 v = { 0 }; u8 wall; float x = pos->x, z = pos->z;
        if (push_out(m, &x, &z, pos->y, SKIN, 1e9f, &v, &wall)) { pos->x = x; pos->z = z; return; }
        float top = pos->y;
        for (int k = 0; k < m->n; k++) if (near_circle(m->v + k, pos->x, pos->z, m->radius)) top = maxf(top, m->v[k].y1);
        pos->y = top; return;
    }
}

void phys_capsule_move(const phys *p, capsule_state *c, float radius, float height, float step_height, float dt, u32 kinds, u32 ignore_body) {
    const vec3 origin = c->pos;
    const float flat = sqrtf(c->vel.x * c->vel.x + c->vel.z * c->vel.z) * dt;
    const int steps = maxi(1, (int)ceilf(flat / (radius * 0.5f)));              /* thinner than any wall can hide in */
    const float reach = (float)steps * radius * 0.5f + radius + 0.5f, climb = (float)steps * step_height + 0.1f;
    const float lo[3] = { origin.x - reach, origin.y + minf(c->vel.y * dt, 0) - climb, origin.z - reach };
    const float hi[3] = { origin.x + reach, origin.y + maxf(c->vel.y * dt, 0) + climb + height, origin.z + reach };
    obb v[MOVE_BOXES]; int n = 0;
    walker w = walk(p, lo, hi, kinds & ~BODY_BIT(BODY_TERRAIN));
    for (u32 id; (id = walk_next(&w)) != PHYS_NONE;) {
        const phys_body *b = p->bodies + id;
        if (id == ignore_body || b->flags & FLAG_OPEN) continue;
        for (int i = 0; i < b->box_count && n < MOVE_BOXES; i++) {
            obb o = obb_of(b, p->bounds[id].s, p->bounds[id].c, b->boxes + i, origin);
            if (!near_circle(&o, 0, 0, reach) || o.y0 > hi[1] - origin.y || o.y1 < lo[1] - origin.y) continue;
            o.body = id; v[n++] = o;
        }
    }
    const mover m = { p, origin, v, n, radius, height };
    vec3 pos = { 0 }, vel = c->vel;
    int grounded = c->grounded && vel.y <= 0;
    c->touching_wall = 0; c->grounded = 0; c->ground_normal = v3(0, 1, 0); c->ground_body = PHYS_NONE;
    escape(&m, &pos);
    const float h = dt / (float)steps;
    for (int i = 0; i < steps; i++) {
        /* In the air only toes catch an edge. On foot the full step counts. */
        const float step = grounded ? step_height : minf(step_height, 0.08f);
        int moved = advance(&m, &pos, &vel, c, step, h, grounded);
        if (!moved && step > SKIN) moved = advance(&m, &pos, &vel, c, SKIN, h, grounded);   /* low roof above the step: treat it as a wall */
        if (!moved) {                                                           /* wedged: fall or stand, but stay */
            const vec3 keep = vel; vel.x = vel.z = 0; c->touching_wall = 1;
            if (!advance(&m, &pos, &vel, c, SKIN, h, grounded)) { vel.y = minf(keep.y, 0); c->grounded = grounded != 0; }
        }
        grounded = c->grounded && vel.y <= 0;
    }
    /* In the crease between two steep walls nothing slides any more. */
    if (!c->grounded && c->ground_normal.y < WALK_NORMAL && v3_len(pos) < 0.0005f) { c->grounded = 1; vel = v3(0, 0, 0); }
    c->pos = v3_add(origin, pos); c->vel = vel;
    const float under = terrain_floor(p->t, c->pos);
    /* Out of a cave's air through a gap in its walls: the rock holds, and nobody comes up on the hill above */
    if (under > c->pos.y + 1 && cave_in(p->t, v3_add(origin, v3(0, 0.3f, 0))) >= 0) { c->pos = origin; c->vel = v3(0, minf(vel.y, 0), 0); return; }
    c->pos.y = maxf(c->pos.y, under);
}
