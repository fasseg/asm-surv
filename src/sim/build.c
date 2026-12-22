/* Base building: snapping, placement rules, building commands, stability, collapse and weather wear. */
#include "sim/sim.h"
#include <stdlib.h>

#define REACH 6.0f
#define MODULE 3.0f
#define STOREY 3.0f
#define FOUNDATION_DEPTH 1.5f
#define TOL 0.12f                  /* how exact two pieces must meet to count as joined */
#define MIN_STABILITY 0.01f
#define VERTICAL_LOSS 0.1f         /* times the load a piece takes from the strength of what it stands on */
#define SIDE_LOSS 2.0f             /* the same when it hangs on sideways: wood spans 3 modules from a wall, composite 10 */
enum { WEAR_PERIOD = 600 };        /* ticks between two weather checks of one piece */
enum { DIRTY = 1, COLLAPSING = 2 };/* values of structure_dirty */

/* A placed or planned piece with its rotation worked out. */
typedef struct part { const piece_def *d; vec3 pos; float yaw, s, c; } part;

static part part_make(const piece_def *d, vec3 pos, float yaw) { return (part){ d, pos, yaw, sinf(yaw), cosf(yaw) }; }
static part part_of(const sim *s, u32 i) { return part_make(&s->c->pieces[s->pieces[i].def], s->pieces[i].pos, s->pieces[i].yaw); }
static vec3 to_local(const part *p, vec3 v) {
    const vec3 d = v3_sub(v, p->pos);
    return v3(p->c * d.x - p->s * d.z, d.y, p->s * d.x + p->c * d.z);
}
static vec3 to_world(const part *p, vec3 v) { return v3_add(p->pos, v3(p->c * v.x + p->s * v.z, v.y, -p->s * v.x + p->c * v.z)); }

static int near(float v, float target) { return fabsf(v - target) < TOL; }
static int is_plate(const piece_def *d) { return d->shape == SHAPE_FOUNDATION || d->shape == SHAPE_FLOOR; }
static int is_full_wall(const piece_def *d) { return d->shape == SHAPE_WALL || d->shape == SHAPE_DOORWAY || d->shape == SHAPE_WINDOW; }
static int is_wall(const piece_def *d) { return is_full_wall(d) || d->shape == SHAPE_HALF_WALL || d->shape == SHAPE_FENCE; }
static int is_slope(const piece_def *d) { return d->shape == SHAPE_ROOF || d->shape == SHAPE_STAIRS; }
static int shape_class(const piece_def *d) { return is_plate(d) ? 0 : is_wall(d) ? 1 : is_slope(d) ? 2 : 3 + d->shape; }
static int alive(const sim *s, u32 i) { return i < (u32)s->piece_top && s->pieces[i].used; }

static const box *model_boxes(const content *c, const piece_def *d, int *count) {
    if (d->model >= c->model_count) { *count = 0; return c->boxes; }
    *count = c->models[d->model].box_count;
    return c->boxes + c->models[d->model].box_first;
}
static void model_bounds(const content *c, const piece_def *d, vec3 *lo, vec3 *hi) {
    int n;
    const box *b = model_boxes(c, d, &n);
    if (!n) { *lo = v3(-0.2f, 0, -0.2f); *hi = v3(0.2f, 0.3f, 0.2f); return; }
    *lo = v3_sub(b[0].center, b[0].half); *hi = v3_add(b[0].center, b[0].half);
    for (int i = 1; i < n; i++) {
        const vec3 l = v3_sub(b[i].center, b[i].half), h = v3_add(b[i].center, b[i].half);
        *lo = v3(minf(lo->x, l.x), minf(lo->y, l.y), minf(lo->z, l.z));
        *hi = v3(maxf(hi->x, h.x), maxf(hi->y, h.y), maxf(hi->z, h.z));
    }
}
/* Small lights, switches and alarms may hang on walls. */
static int is_mountable(const content *c, const piece_def *d) {
    if (d->shape != SHAPE_PROP || (d->device != DEVICE_LIGHT && d->device != DEVICE_SWITCH && d->device != DEVICE_ALARM)) return 0;
    vec3 lo, hi;
    model_bounds(c, d, &lo, &hi);
    return hi.x - lo.x < 0.6f && hi.y - lo.y < 0.6f && hi.z - lo.z < 0.6f;
}

void piece_pose(const piece *p, const piece_def *d, vec3 *pos, float *yaw) {
    *pos = p->pos;
    *yaw = p->yaw;
    if (d->shape != SHAPE_DOOR) return;
    *pos = v3_add(p->pos, yaw_rotate(v3(-0.6f, 0, 0), p->yaw));
    if (p->open) *yaw += p->open == 1 ? PI_F * 0.5f : -PI_F * 0.5f;
}

/* An open door's body swings along, so that it can still be aimed at. */
static void body_sync(sim *s, u32 i) {
    piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    int n;
    const box *b = model_boxes(s->c, d, &n);
    vec3 pos; float yaw;
    piece_pose(p, d, &pos, &yaw);
    if (p->body != PHYS_NONE) phys_move(s->phys, p->body, pos, yaw);
    else if (n) p->body = phys_add(s->phys, BODY_PIECE, i, pos, yaw, 1, b, n);
}

/* --- stability --- */

/* How a carries b: 0 not at all, 1 from below, 2 sideways. */
static int relation(const content *c, const part *a, const part *b) {
    const piece_def *da = a->d, *db = b->d;
    const vec3 d = to_local(a, b->pos);
    const float ax = fabsf(d.x), az = fabsf(d.z);
    if (db->shape == SHAPE_PROP) {
        if (is_plate(da)) return near(d.y, 0) && ax < 1.55f && az < 1.55f;
        if (is_wall(da)) return ax < 1.55f && az < 0.45f && d.y > -0.1f && d.y < 3 && is_mountable(c, db);
        if (da->shape != SHAPE_PROP || ax > 3 || az > 3) return 0;
        vec3 lo, hi;
        model_bounds(c, da, &lo, &hi);
        return near(d.y, hi.y) && hi.y > 0.2f && d.x > lo.x && d.x < hi.x && d.z > lo.z && d.z < hi.z;
    }
    if (da->shape == SHAPE_PROP || minf(fabsf(a->s * b->c - a->c * b->s), fabsf(a->c * b->c + a->s * b->s)) > 0.05f) return 0;
    const int same = near(ax, 0) && near(az, 0);
    const int edge = (near(ax, 1.5f) && near(az, 0)) || (near(ax, 0) && near(az, 1.5f));
    const int corner = near(ax, 1.5f) && near(az, 1.5f);
    const int next = (near(ax, 3) && near(az, 0)) || (near(ax, 0) && near(az, 3));
    const int level = near(d.y, 0), above = near(d.y, STOREY);
    const int on_wall = is_full_wall(da) && above && near(ax, 0) && near(az, 1.5f);
    switch (db->shape) {
    case SHAPE_FOUNDATION: return 0;
    case SHAPE_DOOR: return da->shape == SHAPE_DOORWAY && same && level;
    case SHAPE_WALL: case SHAPE_DOORWAY: case SHAPE_WINDOW: case SHAPE_HALF_WALL: case SHAPE_FENCE:
        return (is_plate(da) && edge && level) || (is_full_wall(da) && same && above);
    case SHAPE_PILLAR:
        return (is_plate(da) && corner && level) || (da->shape == SHAPE_PILLAR && same && above);
    case SHAPE_FLOOR:
        if (on_wall || (da->shape == SHAPE_PILLAR && corner && above)) return 1;
        if ((is_plate(da) && next && level) || (is_slope(da) && above && near(d.x, 0) && near(d.z, -3))) return 2;
        return da->shape == SHAPE_ROOF && next && level ? 2 : 0;
    case SHAPE_ROOF: {
        if (on_wall || (is_plate(da) && same && level) || (da->shape == SHAPE_PILLAR && corner && above)) return 1;
        const vec3 r = to_local(b, a->pos);
        if (is_full_wall(da) && near(r.y, 0) && near(r.x, 0) && near(r.z, -1.5f)) return 1;   /* wall under the ridge */
        if (is_plate(da)) return next && level ? 2 : 0;
        if (da->shape != SHAPE_ROOF) return 0;
        return (next && level) || (near(d.x, 0) && ((above && near(d.z, -3)) || (near(d.y, -STOREY) && near(d.z, 3)))) ? 2 : 0;
    }
    case SHAPE_STAIRS: {
        if (is_plate(da) && same && level) return 1;
        const vec3 r = to_local(b, a->pos);
        if (is_plate(da) && near(r.y, STOREY) && near(r.x, 0) && near(r.z, -3)) return 1;     /* leans against the upper floor */
        return da->shape == SHAPE_STAIRS && above && near(d.x, 0) && near(d.z, -3) ? 2 : 0;
    }
    default: return 0;
    }
}

/* What b's stability becomes when a, itself at `stability`, carries it. */
static float carry(const piece_def *a, float stability, const piece_def *b, int rel) {
    if (b->shape == SHAPE_PROP || b->strength <= 0 || a->strength <= 0) return stability;
    const float left = stability * a->strength - b->load * (rel == 1 ? VERTICAL_LOSS : SIDE_LOSS);
    return clampf(left / b->strength, 0, 1);
}

static int stands_on_ground(const sim *s, const piece_def *d, vec3 pos) {
    if (d->shape == SHAPE_FOUNDATION) return 1;
    if (d->shape == SHAPE_DOOR || (d->shape != SHAPE_PROP && d->needs_support)) return 0;
    return fabsf(pos.y - terrain_height(s->ground, pos.x, pos.z)) < 0.35f;
}
/* Props may also stand on or hang from ruins. */
static int touches_ruin(const sim *s, const piece_def *d, vec3 pos) {
    if (d->shape != SHAPE_PROP) return 0;
    u32 hit;
    return phys_sphere(s->phys, v3_add(pos, v3(0, 0.1f, 0)), 0.25f, BODY_BIT(BODY_PROP), &hit, 1) > 0;
}

enum { HASH_SIZE = 8192 };
#define HASH_CELL 3.5f             /* longer than any joint, so that 27 cells hold all neighbours */
static struct { part p[MAX_PIECES]; float value[MAX_PIECES]; u8 done[MAX_PIECES]; i32 cell[MAX_PIECES][3]; i32 next[MAX_PIECES], head[HASH_SIZE]; u32 heap[MAX_PIECES]; int slot[MAX_PIECES], heap_n; } W;
static u32 cell_hash(int x, int y, int z) { return hash_u32((u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)z * 83492791u) % HASH_SIZE; }

static void heap_up(int k) {
    const u32 v = W.heap[k];
    while (k && W.value[W.heap[(k - 1) / 2]] < W.value[v]) { W.heap[k] = W.heap[(k - 1) / 2]; W.slot[W.heap[k]] = k; k = (k - 1) / 2; }
    W.heap[k] = v; W.slot[v] = k;
}
static u32 heap_pop(void) {
    const u32 top = W.heap[0], v = W.heap[--W.heap_n];
    int k = 0;
    for (;;) {
        int m = 2 * k + 1;
        if (m >= W.heap_n) break;
        if (m + 1 < W.heap_n && W.value[W.heap[m + 1]] > W.value[W.heap[m]]) m++;
        if (W.value[W.heap[m]] <= W.value[v]) break;
        W.heap[k] = W.heap[m]; W.slot[W.heap[k]] = k; k = m;
    }
    W.heap[k] = v; W.slot[v] = k;
    return top;
}
static void offer(u32 i, float value) {
    if (W.done[i] || value <= MIN_STABILITY || value <= W.value[i]) return;
    W.value[i] = value;
    if (W.slot[i] < 0) { W.slot[i] = W.heap_n; W.heap[W.heap_n++] = i; }
    heap_up(W.slot[i]);
}

/* One pass from the ground up, strongest first, so every piece is settled once. Returns how many hang in the air. */
static int stability_solve(sim *s) {
    memset(W.head, 0xff, sizeof W.head);
    W.heap_n = 0;
    for (int i = 0; i < s->piece_top; i++) {
        if (!s->pieces[i].used) continue;
        W.p[i] = part_of(s, i);
        W.value[i] = 0; W.done[i] = 0; W.slot[i] = -1;
        const vec3 p = W.p[i].pos;
        W.cell[i][0] = (i32)floorf(p.x / HASH_CELL); W.cell[i][1] = (i32)floorf(p.y / HASH_CELL); W.cell[i][2] = (i32)floorf(p.z / HASH_CELL);
        const u32 h = cell_hash(W.cell[i][0], W.cell[i][1], W.cell[i][2]);
        W.next[i] = W.head[h]; W.head[h] = i;
        if (stands_on_ground(s, W.p[i].d, p)) offer(i, 1);
    }
    for (int round = 0; round < 2; round++) {
        while (W.heap_n) {
            const u32 a = heap_pop();
            W.done[a] = 1;
            const i32 *ca = W.cell[a];
            for (int y = ca[1] - 1; y <= ca[1] + 1; y++) for (int z = ca[2] - 1; z <= ca[2] + 1; z++) for (int x = ca[0] - 1; x <= ca[0] + 1; x++)
                for (i32 b = W.head[cell_hash(x, y, z)]; b >= 0; b = W.next[b]) {
                    if (W.done[b] || W.cell[b][0] != x || W.cell[b][1] != y || W.cell[b][2] != z) continue;
                    const vec3 d = v3_sub(W.p[b].pos, W.p[a].pos);
                    if (v3_dot(d, d) > 4.5f * 4.5f) continue;
                    const int rel = relation(s->c, &W.p[a], &W.p[b]);
                    if (rel) offer(b, carry(W.p[a].d, W.value[a], W.p[b].d, rel));
                }
        }
        /* The few props left over may stand in ruins, and carry others in turn. */
        if (!round) for (int i = 0; i < s->piece_top; i++)
            if (s->pieces[i].used && !W.done[i] && touches_ruin(s, W.p[i].d, W.p[i].pos)) offer(i, 1);
    }
    int loose = 0;
    for (int i = 0; i < s->piece_top; i++) {
        if (!s->pieces[i].used) continue;
        s->pieces[i].stability = W.done[i] ? W.value[i] : 0;
        loose += !W.done[i];
    }
    return loose;
}

/* --- placement rules --- */

static int nearby_pieces(const sim *s, vec3 center, float radius, u32 *out, int max) {
    u32 bodies[256];
    const int n = phys_sphere(s->phys, center, radius, BODY_BIT(BODY_PIECE), bodies, mini(max, COUNT(bodies)));
    int count = 0;
    for (int i = 0; i < n && i < max; i++) {
        const u32 p = phys_get(s->phys, bodies[i])->owner;
        if (!alive(s, p)) continue;
        int k = count++;                              /* sorted: the grid's order depends on history */
        for (; k && out[k - 1] > p; k--) out[k] = out[k - 1];
        out[k] = p;
    }
    return count;
}

/* Both on one building grid, where touching and crossing at the joints is intended. */
static int same_grid(const part *a, const part *b) {
    if (minf(fabsf(a->s * b->c - a->c * b->s), fabsf(a->c * b->c + a->s * b->s)) > 0.03f) return 0;
    const vec3 d = to_local(a, b->pos);
    const float x = d.x / 1.5f, y = d.y / STOREY, z = d.z / 1.5f;
    const int low = a->d->shape == SHAPE_FENCE || a->d->shape == SHAPE_HALF_WALL || b->d->shape == SHAPE_FENCE || b->d->shape == SHAPE_HALF_WALL;
    return fabsf(x - roundf(x)) < 0.1f && fabsf(z - roundf(z)) < 0.1f && (low || fabsf(y - roundf(y)) < 0.05f);
}

static int hits_capsule(const part *p, const box *boxes, int n, vec3 feet, float radius, float height) {
    const vec3 l = to_local(p, feet);
    for (int i = 0; i < n; i++)
        if (fabsf(l.x - boxes[i].center.x) < boxes[i].half.x + radius && fabsf(l.z - boxes[i].center.z) < boxes[i].half.z + radius &&
            l.y + 0.05f < boxes[i].center.y + boxes[i].half.y && l.y + height > boxes[i].center.y - boxes[i].half.y) return 1;
    return 0;
}

static void ground_range(const sim *s, const part *p, float *lo, float *hi) {
    *lo = 1e9f; *hi = -1e9f;
    for (int i = 0; i < 9; i++) {
        const vec3 w = to_world(p, v3((i % 3 - 1) * 1.5f, 0, (i / 3 - 1) * 1.5f));
        const float h = terrain_height(s->ground, w.x, w.z);
        *lo = minf(*lo, h); *hi = maxf(*hi, h);
    }
}

/* Best support the neighbours give; `self` is left out. */
static float support_at(const sim *s, const part *p, u32 self, int *found) {
    *found = 0;
    if (stands_on_ground(s, p->d, p->pos) || touches_ruin(s, p->d, p->pos)) { *found = 1; return 1; }
    u32 list[256];
    const int n = nearby_pieces(s, p->pos, 4.5f, list, COUNT(list));
    float best = 0;
    for (int i = 0; i < n; i++) {
        if (list[i] == self) continue;
        const part a = part_of(s, list[i]);
        const int rel = relation(s->c, &a, p);
        if (!rel) continue;
        *found = 1;
        best = maxf(best, carry(a.d, s->pieces[list[i]].stability, p->d, rel));
    }
    return best;
}

/* Short reason why the piece can't go there, or 0. */
static const char *placement_problem(const sim *s, u32 who, const part *p, float *stability) {
    const piece_def *d = p->d;
    *stability = 0;
    if (!isfinite(p->pos.x + p->pos.y + p->pos.z + p->yaw) || fabsf(p->pos.x) > WORLD_HALF - 8 || fabsf(p->pos.z) > WORLD_HALF - 8 || fabsf(p->pos.y) > 2000) return "Outside the region";
    const float land = terrain_height(s->ground, p->pos.x, p->pos.z);
    if (is_plate(d)) {
        float lo, hi;
        ground_range(s, p, &lo, &hi);
        if (hi > p->pos.y + 0.02f) return "Ground is too high";
        if (d->shape == SHAPE_FOUNDATION && lo < p->pos.y - FOUNDATION_DEPTH - 0.05f) return "Ground is too low";
    } else if (d->shape == SHAPE_PROP) {
        if (land > p->pos.y + 0.35f) return "Below the ground";
        if (d->needs_ground && fabsf(p->pos.y - land) > 0.35f) return "Must stand on the ground";
    }
    int n;
    const box *boxes = model_boxes(s->c, d, &n);
    piece planned = { .pos = p->pos, .yaw = p->yaw };
    vec3 pos; float yaw;
    piece_pose(&planned, d, &pos, &yaw);
    u32 bodies[64];
    const u32 kinds = BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_NODE) | BODY_BIT(BODY_LOOT);
    const int hits = n ? phys_overlap(s->phys, pos, yaw, boxes, n, kinds, 0.03f, bodies, COUNT(bodies)) : 0;
    for (int i = 0; i < hits && i < (int)COUNT(bodies); i++) {
        const phys_body *b = phys_get(s->phys, bodies[i]);
        if (b->kind == BODY_NODE) return "Trees or rocks in the way";
        if (b->kind != BODY_PIECE) return "Ruins in the way";
        if (!alive(s, b->owner)) continue;
        const part o = part_of(s, b->owner);
        if (d->shape != SHAPE_PROP && o.d->shape != SHAPE_PROP && same_grid(&o, p)) {
            const vec3 l = to_local(&o, p->pos);
            if (shape_class(o.d) == shape_class(d) && fabsf(l.x) + fabsf(l.z) < 0.4f && fabsf(l.y) < 0.5f) return "Already built here";
            continue;
        }
        if (o.d->shape == SHAPE_DOOR && s->pieces[b->owner].open) continue;
        return "Something is in the way";
    }
    const part leaf = part_make(d, pos, yaw);
    for (u32 k = 0; k < (u32)s->player_top; k++) {    /* nobody gets walled in where they stand */
        const player *o = &s->players[k];
        if (!player_active(s, k) || o->cheats.noclip || o->life.dead || !hits_capsule(&leaf, boxes, n, o->body.pos, 0.3f, 1.75f)) continue;
        return k == who ? "You are in the way" : "Somebody is in the way";
    }
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *cr = &s->creatures[i];
        if (!cr->used || cr->mode == CM_DEAD) continue;
        const creature_def *cd = &s->c->creatures[cr->def];
        if (v3_dist(cr->body.pos, p->pos) < 6 && hits_capsule(&leaf, boxes, n, cr->body.pos, cd->radius, cd->height)) return "A creature is in the way";
    }
    int found;
    *stability = support_at(s, p, NONE32, &found);
    if (!found) return d->shape == SHAPE_DOOR ? "Needs a doorway" : "Needs support";
    if (*stability <= MIN_STABILITY) return "Too far from support";
    return 0;
}

/* --- snapping --- */

typedef struct socket { vec3 pos; float yaw, score; } socket;
enum { SPIN_ANY, SPIN_FLIP, SPIN_FIXED };
typedef struct snapper { const piece_def *d; vec3 origin, dir, aim; float reach_t, yaw; socket best[12]; int count; } snapper;

static float ray_distance(const snapper *q, vec3 p) {
    const float t = clampf(v3_dot(v3_sub(p, q->origin), q->dir), 0, q->reach_t + 0.3f);
    return v3_dist(p, v3_mad(q->origin, q->dir, t));
}
static vec3 piece_middle(const piece_def *d, vec3 pos) {
    if (!is_plate(d)) pos.y += d->shape == SHAPE_PROP ? 0.4f : d->shape == SHAPE_HALF_WALL ? 0.55f : 1.45f;
    return pos;
}

static void socket_add(snapper *q, const part *base, vec3 local, float turn, int spin) {
    socket k = { .pos = to_world(base, local), .yaw = base->yaw + turn };
    const vec3 middle = piece_middle(q->d, k.pos);
    k.score = minf(v3_dist(q->aim, k.pos), minf(ray_distance(q, middle) + 0.3f, ray_distance(q, k.pos) + 0.15f)) + 0.03f * v3_dist(q->origin, middle);
    if (k.score > 1.9f || minf(v3_dist(q->origin, k.pos), v3_dist(q->origin, middle)) > REACH) return;
    if (spin != SPIN_FIXED) {
        const float step = spin == SPIN_ANY ? PI_F * 0.5f : PI_F;
        k.yaw += roundf((q->yaw - k.yaw) / step) * step;
    }
    k.yaw = remainderf(k.yaw, 2 * PI_F);
    for (int i = 0; i < q->count; i++)
        if (v3_dist(q->best[i].pos, k.pos) < 0.05f && fabsf(remainderf(q->best[i].yaw - k.yaw, 2 * PI_F)) < 0.05f) return;
    int i = q->count < (int)COUNT(q->best) ? q->count++ : (int)COUNT(q->best) - 1;
    if (i == (int)COUNT(q->best) - 1 && q->count == (int)COUNT(q->best) && q->best[i].score > 0 && q->best[i].score <= k.score) return;
    for (; i && q->best[i - 1].score > k.score; i--) q->best[i] = q->best[i - 1];
    q->best[i] = k;
}

static void sockets_of(const sim *s, snapper *q, const part *a, int on_ground) {
    const piece_def *d = q->d, *o = a->d;
    const float quarter = PI_F * 0.5f;
    static const float side[4][2] = { { 0, -1 }, { -1, 0 }, { 0, 1 }, { 1, 0 } };
    if (d->shape == SHAPE_FOUNDATION || d->shape == SHAPE_FLOOR) {
        if (d->shape == SHAPE_FOUNDATION ? o->shape == SHAPE_FOUNDATION : is_plate(o))
            for (int i = 0; i < 4; i++) socket_add(q, a, v3(side[i][0] * MODULE, 0, side[i][1] * MODULE), 0, SPIN_ANY);
        if (d->shape == SHAPE_FOUNDATION) return;
        if (is_full_wall(o)) for (int i = -1; i <= 1; i += 2) socket_add(q, a, v3(0, STOREY, i * 1.5f), 0, SPIN_ANY);
        if (o->shape == SHAPE_PILLAR) for (int i = 0; i < 4; i++) socket_add(q, a, v3(i & 1 ? 1.5f : -1.5f, STOREY, i & 2 ? 1.5f : -1.5f), 0, SPIN_ANY);
        if (is_slope(o)) socket_add(q, a, v3(0, STOREY, -MODULE), 0, SPIN_ANY);
    } else if (is_wall(d)) {
        if (is_plate(o)) for (int i = 0; i < 4; i++) socket_add(q, a, v3(side[i][0] * 1.5f, 0, side[i][1] * 1.5f), i & 1 ? quarter : 0, SPIN_FLIP);
        if (is_full_wall(o)) socket_add(q, a, v3(0, STOREY, 0), 0, SPIN_FLIP);
        if (is_wall(o) && on_ground && !d->needs_support) {          /* a fence line follows the ground */
            for (int i = 0; i < 6; i++) {
                const float dir = i & 1 ? 1 : -1;
                vec3 l = i < 2 ? v3(dir * MODULE, 0, 0) : v3(dir * 1.5f, 0, i < 4 ? 1.5f : -1.5f);
                const vec3 w = to_world(a, l);
                l.y = terrain_height(s->ground, w.x, w.z) - a->pos.y;
                socket_add(q, a, l, i < 2 ? 0 : quarter, SPIN_FLIP);
            }
        }
    } else if (d->shape == SHAPE_ROOF) {
        if (is_plate(o)) socket_add(q, a, v3(0, 0, 0), 0, SPIN_ANY);
        if (is_full_wall(o)) for (int i = -1; i <= 1; i += 2) socket_add(q, a, v3(0, STOREY, i * 1.5f), 0, SPIN_ANY);
        if (o->shape == SHAPE_PILLAR) for (int i = 0; i < 4; i++) socket_add(q, a, v3(i & 1 ? 1.5f : -1.5f, STOREY, i & 2 ? 1.5f : -1.5f), 0, SPIN_ANY);
        if (o->shape == SHAPE_ROOF) {
            socket_add(q, a, v3(-MODULE, 0, 0), 0, SPIN_FIXED);
            socket_add(q, a, v3(MODULE, 0, 0), 0, SPIN_FIXED);
            socket_add(q, a, v3(0, 0, -MODULE), PI_F, SPIN_FIXED);
            socket_add(q, a, v3(0, STOREY, -MODULE), 0, SPIN_FIXED);
            socket_add(q, a, v3(0, -STOREY, MODULE), 0, SPIN_FIXED);
        }
    } else if (d->shape == SHAPE_STAIRS) {
        if (is_plate(o)) {
            socket_add(q, a, v3(0, 0, 0), 0, SPIN_ANY);
            /* Up to this floor from outside: the stairs' high side (local -z) faces it. */
            for (int i = 0; i < 4; i++) socket_add(q, a, v3(side[i][0] * MODULE, -STOREY, side[i][1] * MODULE), i * quarter + PI_F, SPIN_FIXED);
        }
        if (o->shape == SHAPE_STAIRS) socket_add(q, a, v3(0, STOREY, -MODULE), 0, SPIN_FIXED);
    } else if (d->shape == SHAPE_PILLAR) {
        if (is_plate(o)) for (int i = 0; i < 4; i++) socket_add(q, a, v3(i & 1 ? 1.5f : -1.5f, 0, i & 2 ? 1.5f : -1.5f), 0, SPIN_ANY);
        if (o->shape == SHAPE_PILLAR) socket_add(q, a, v3(0, STOREY, 0), 0, SPIN_ANY);
    } else if (d->shape == SHAPE_DOOR && o->shape == SHAPE_DOORWAY) socket_add(q, a, v3(0, 0, 0), 0, SPIN_FLIP);
}

static void finish(const sim *s, u32 who, const piece_def *d, placement *out) {
    const part p = part_make(d, out->pos, out->yaw);
    out->why = placement_problem(s, who, &p, &out->stability);
    out->ok = !out->why;
    if (!out->why) out->why = "";
}

static void place_prop(const sim *s, u32 who, const piece_def *d, const ray_hit *hit, int has_hit, vec3 far_point, placement *out) {
    const u32 kinds = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP);
    vec3 lo, hi, from = far_point;
    model_bounds(s->c, d, &lo, &hi);
    if (has_hit) {
        if (hit->normal.y > 0.7f) { out->pos = hit->pos; finish(s, who, d, out); return; }
        if (hit->kind != BODY_TERRAIN && fabsf(hit->normal.y) < 0.3f && is_mountable(s->c, d)) {
            out->yaw = atan2f(-hit->normal.x, -hit->normal.z);       /* the front, local -z, looks away from the wall */
            out->pos = v3_mad(hit->pos, hit->normal, hi.z + 0.01f);
            out->pos.y -= (hi.y - lo.y) * 0.5f;
            finish(s, who, d, out);
            return;
        }
        /* Aimed at a wall: stand in front of it. */
        from = v3_mad(hit->pos, hit->normal, maxf(maxf(hi.x, -lo.x), maxf(hi.z, -lo.z)) + 0.15f);
    }
    ray_hit down;
    if (phys_raycast(s->phys, v3_add(from, v3(0, 0.05f, 0)), v3(0, -1, 0), REACH, kinds, PHYS_NONE, &down)) { out->pos = down.pos; finish(s, who, d, out); return; }
    out->pos = from;
    out->why = "Too far away";
}

void build_snap(const sim *s, u32 who, int piece_def_index, vec3 origin, vec3 dir, float yaw, placement *out) {
    *out = (placement){ .pos = origin, .yaw = remainderf(yaw, 2 * PI_F), .why = "Unknown piece" };
    if (piece_def_index < 0 || piece_def_index >= s->c->piece_count || who >= MAX_PLAYERS) return;
    const piece_def *d = &s->c->pieces[piece_def_index];
    dir = v3_norm(dir);
    ray_hit hit;
    const u32 kinds = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_NODE);
    const int has_hit = phys_raycast(s->phys, origin, dir, REACH, kinds, PHYS_NONE, &hit);
    snapper q = { .d = d, .origin = origin, .dir = dir, .yaw = yaw, .reach_t = has_hit ? hit.t : 4.5f };
    q.aim = has_hit ? hit.pos : v3_mad(origin, dir, 4.5f);
    out->pos = q.aim;
    if (d->shape == SHAPE_PROP) {
        place_prop(s, who, d, &hit, has_hit, q.aim, out);
        if (out->ok && v3_dist(origin, out->pos) > REACH + 0.5f) { out->ok = 0; out->why = "Too far away"; }
        return;
    }
    u32 list[256];
    const int n = nearby_pieces(s, v3_mad(origin, dir, q.reach_t * 0.5f), q.reach_t * 0.5f + 4.5f, list, COUNT(list));
    for (int i = 0; i < n; i++) {
        const part a = part_of(s, list[i]);
        if (a.d->shape != SHAPE_PROP) sockets_of(s, &q, &a, stands_on_ground(s, a.d, a.pos));
    }
    for (int i = 0; i < q.count; i++) {
        placement p = { .pos = q.best[i].pos, .yaw = q.best[i].yaw };
        finish(s, who, d, &p);
        if (!i || p.ok) *out = p;
        if (p.ok) return;
    }
    if (q.count && d->shape == SHAPE_FOUNDATION && strcmp(out->why, "Already built here") != 0) return;
    const int free_standing = d->shape == SHAPE_FOUNDATION || (d->shape != SHAPE_DOOR && d->shape != SHAPE_FLOOR && d->shape != SHAPE_ROOF && !d->needs_support);
    if (!free_standing || !has_hit || hit.kind != BODY_TERRAIN) {
        if (!q.count) out->why = !has_hit ? "Too far away" : d->shape == SHAPE_DOOR ? "Needs a doorway" : d->shape == SHAPE_FOUNDATION ? "Aim at the ground" : "Needs support";
        return;
    }
    placement p = { .pos = hit.pos, .yaw = remainderf(yaw, 2 * PI_F) };
    if (d->shape == SHAPE_FOUNDATION) {
        const part f = part_make(d, p.pos, p.yaw);
        float lo, hi;
        ground_range(s, &f, &lo, &hi);
        p.pos.y = hi + 0.1f;
        if (hi + 0.1f - lo > FOUNDATION_DEPTH) { p.why = "Ground is too steep"; *out = p; return; }
    }
    finish(s, who, d, &p);
    *out = p;
}

/* --- creating and removing --- */

static void drop_stack(sim *s, item_stack *st, vec3 pos) {
    if (!stack_empty(st)) drop_spawn(s, *st, v3_add(pos, v3(rng_range(&s->rng, -0.4f, 0.4f), 0.5f, rng_range(&s->rng, -0.4f, 0.4f))), v3(0, 1, 0));
    *st = EMPTY_STACK;
}

static int device_create(sim *s, u32 pi, const piece_def *d) {
    int di = 0, ci = s->layout ? s->layout->loot_count : 0;
    while (di < s->device_top && s->devices[di].used) di++;
    if (di >= MAX_DEVICES) return -1;
    if (d->slots) {
        while (ci < s->container_top && s->containers[ci].used) ci++;
        if (ci >= MAX_CONTAINERS) return -1;
    }
    device *v = &s->devices[di];
    memset(v, 0, sizeof *v);
    v->used = 1; v->kind = d->device; v->piece = pi;
    v->container = v->power_net = v->water_net = NONE16;
    v->filter = d->device == DEVICE_CONVEYOR || d->device == DEVICE_SORTER || d->device == DEVICE_FARM_PLOT ? NONE16 : 0;
    v->target = NONE32;
    const vec3 p = s->pieces[pi].pos;
    v->temperature = air_temperature(&s->weather, terrain_biome(s->ground, p.x, p.z), s->time, p.y);
    /* how open the place is to sun, rain, wind or water: below 0 = to be measured by network.c */
    v->timer = d->device == DEVICE_SOLAR || d->device == DEVICE_WIND || d->device == DEVICE_PUMP || d->device == DEVICE_RAIN_COLLECTOR || d->device == DEVICE_FARM_PLOT ? -1 : 0;
    for (int i = 0; i < QUEUE_LEN; i++) { v->queue[i].recipe = NONE16; for (int k = 0; k < 6; k++) v->queue[i].inputs[k] = EMPTY_STACK; }
    if (d->slots) {
        container *c = &s->containers[ci];
        memset(c, 0, sizeof *c);
        c->used = 1; c->slots = (u8)mini(d->slots, CONTAINER_SLOTS); c->owner = pi;
        for (int i = 0; i < CONTAINER_SLOTS; i++) c->slot[i] = EMPTY_STACK;
        v->container = (u16)ci;
        s->container_top = maxi(s->container_top, ci + 1);
    }
    s->device_top = maxi(s->device_top, di + 1);
    s->network_dirty = 1;
    return di;
}

static void device_remove(sim *s, u32 di, vec3 pos) {
    device *v = &s->devices[di];
    if (v->container != NONE16) {
        container *c = &s->containers[v->container];
        for (int i = 0; i < c->slots; i++) drop_stack(s, &c->slot[i], pos);
        container_closed(s, v->container);
        c->used = 0;
    }
    for (int i = 0; i < QUEUE_LEN; i++) if (v->queue[i].count) for (int k = 0; k < 6; k++) drop_stack(s, &v->queue[i].inputs[k], pos);
    for (int i = 0; i < s->link_top; i++) if (s->links[i].used && (s->links[i].a == di || s->links[i].b == di)) s->links[i].used = 0;
    for (int i = 0; i < s->player_top; i++) if (s->players[i].open_device == di) s->players[i].open_device = NONE32;
    v->used = 0;
    s->network_dirty = 1;
}

/* Removes the piece and everything that hangs on it. The caller reports it and marks the structure. */
static void piece_erase(sim *s, u32 i) {
    piece *p = &s->pieces[i];
    if (p->device != NONE16) device_remove(s, p->device, p->pos);
    if (p->body != PHYS_NONE) phys_remove(s->phys, p->body);
    for (int k = 0; k < s->player_top; k++) if (s->players[k].bed_piece == i) s->players[k].bed_piece = NONE32;
    base_leave(s, i);
    memset(p, 0, sizeof *p);
    p->def = p->device = p->owner = p->base = NONE16;
    p->body = PHYS_NONE;
    while (s->piece_top && !s->pieces[s->piece_top - 1].used) s->piece_top--;
    s->rooms_dirty = 1;
}

/* --- bases --- */

/* Online the pieces fall into bases by where they stand: two pieces whose BASE_CELL squares are the same or touch belong
 * together, and so on from piece to piece. That needs no search and gives the same answer on every machine. A base grows
 * and merges; it does not split when a bridge between two halves goes, only ends with its last piece. */
#define BASE_CELL 16.0f
enum { BASE_GRID = 256 };                             /* squares across the region */
typedef struct base_cell { u16 base, count; } base_cell;

static int is_core(const sim *s, u32 i) { return s->pieces[i].def < s->c->piece_count && s->c->pieces[s->pieces[i].def].device == DEVICE_CLIMATE_CORE; }
static int cell_of(vec3 pos) {
    const int x = clampi((int)floorf((pos.x + WORLD_HALF) / BASE_CELL), 0, BASE_GRID - 1), z = clampi((int)floorf((pos.z + WORLD_HALF) / BASE_CELL), 0, BASE_GRID - 1);
    return z * BASE_GRID + x;
}

/* The squares follow from the pieces, so they are made when first asked for and thrown away by sim_rebuild. */
static base_cell *cells(sim *s) {
    if (s->base_cells) return s->base_cells;
    base_cell *g = s->base_cells = malloc(sizeof *g * BASE_GRID * BASE_GRID);
    if (!g) die("out of memory");
    for (int i = 0; i < BASE_GRID * BASE_GRID; i++) g[i] = (base_cell){ NONE16, 0 };
    for (int i = 0; i < s->piece_top; i++) {
        const piece *p = &s->pieces[i];
        if (!p->used || p->base >= MAX_BASES) continue;
        g[cell_of(p->pos)].base = p->base;
        g[cell_of(p->pos)].count++;
    }
    return g;
}

static void base_merge(sim *s, u32 to, u32 from) {
    base_state *a = &s->bases[to], *b = &s->bases[from];
    base_cell *g = cells(s);
    for (int i = 0; i < s->piece_top; i++)
        if (s->pieces[i].used && s->pieces[i].base == from) { s->pieces[i].base = (u16)to; g[cell_of(s->pieces[i].pos)].base = (u16)to; }
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used && s->creatures[i].base == from) s->creatures[i].base = (u16)to;
    a->pieces = (u16)(a->pieces + b->pieces);
    /* One raid at most: the one that is further along goes on, with its strength */
    if (b->raid > a->raid) { a->raid = b->raid; a->who = b->who; a->heat = b->heat; a->timer = b->timer; a->pos = b->pos; }
    else if (!a->raid) a->heat = maxf(a->heat, b->heat);
    *b = (base_state){ 0 };
}

void base_join(sim *s, u32 i) {
    if (!alive(s, i)) return;
    piece *p = &s->pieces[i];
    p->base = NONE16;
    if (is_core(s, i)) return;                        /* the world's, nobody's base */
    if (!s->rules.online) { p->base = 0; s->bases[0].pieces++; return; }
    base_cell *g = cells(s);
    const int at = cell_of(p->pos), cx = at % BASE_GRID, cz = at / BASE_GRID;
    u32 to = NONE32;
    for (int z = maxi(cz - 1, 0); z <= mini(cz + 1, BASE_GRID - 1); z++)
        for (int x = maxi(cx - 1, 0); x <= mini(cx + 1, BASE_GRID - 1); x++) {
            const u32 b = g[z * BASE_GRID + x].base;
            if (b >= MAX_BASES || b == to) continue;
            if (to == NONE32) to = b;
            else { base_merge(s, to < b ? to : b, to < b ? b : to); to = to < b ? to : b; }
        }
    if (to == NONE32) {
        for (u32 b = 0; b < MAX_BASES && to == NONE32; b++) if (!s->bases[b].used) to = b;
        if (to == NONE32) return;                     /* more camps than the world has room for: this one draws no raids */
        s->bases[to] = (base_state){ .used = 1, .who = NOBODY, .pos = p->pos };
    }
    p->base = (u16)to;
    s->bases[to].pieces++;
    g[at].base = (u16)to;
    g[at].count++;
}

void base_leave(sim *s, u32 i) {
    if (!alive(s, i) || s->pieces[i].base >= MAX_BASES) return;
    base_state *b = &s->bases[s->pieces[i].base];
    if (b->pieces) b->pieces--;
    s->pieces[i].base = NONE16;
    if (!s->rules.online) return;                     /* the one base of a single-player game stays */
    base_cell *c = &cells(s)[cell_of(s->pieces[i].pos)];
    if (c->count && !--c->count) c->base = NONE16;
    if (!b->pieces && b->raid == RAID_NONE) *b = (base_state){ 0 };   /* a raid that is on ends first: creatures.c */
}

/* Bases from nothing but where the pieces stand. What base 0 knew (heat, a raid on its way) stays with the pieces around
 * the one who may be raided, and those stay base 0: raiders keep their aim. */
void bases_rebuild(sim *s) {
    const base_state old = s->bases[0];
    memset(s->bases, 0, sizeof s->bases);
    free(s->base_cells);
    s->base_cells = 0;
    for (int i = 0; i < s->piece_top; i++) s->pieces[i].base = NONE16;
    if (!s->rules.online) {
        s->bases[0] = (base_state){ .used = 1, .raid = old.raid, .who = old.who, .heat = old.heat, .timer = old.timer, .pos = old.pos };
        for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used) base_join(s, (u32)i);
        return;
    }
    /* First the piece that base 0's state belongs to: the bed of its player, else what stands closest to them */
    const u32 who = old.who < MAX_PLAYERS && s->players[old.who].used ? old.who : 0;
    u32 first = NONE32;
    if (s->players[who].used) {
        const player *p = &s->players[who];
        float best = 1e18f;
        if (alive(s, p->bed_piece)) first = p->bed_piece;
        else for (int i = 0; i < s->piece_top; i++) {
            if (!s->pieces[i].used || is_core(s, (u32)i)) continue;
            const vec3 d = v3_sub(s->pieces[i].pos, p->body.pos);
            if (v3_dot(d, d) < best) { best = v3_dot(d, d); first = (u32)i; }
        }
    }
    if (first != NONE32) base_join(s, first);
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && (u32)i != first) base_join(s, (u32)i);
    if (first != NONE32 && s->pieces[first].base == 0) {
        base_state *b = &s->bases[0];
        b->raid = old.raid; b->who = old.who; b->heat = old.heat; b->timer = old.timer;   /* pos: that piece, where a raid would go */
    }
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used && s->creatures[i].raid) s->creatures[i].base = 0;
}

u32 base_at(sim *s, vec3 pos) {
    if (!s->rules.online) return 0;
    const base_cell *g = cells(s);
    const int at = cell_of(pos), cx = at % BASE_GRID, cz = at / BASE_GRID;
    if (g[at].base < MAX_BASES) return g[at].base;
    for (int z = maxi(cz - 1, 0); z <= mini(cz + 1, BASE_GRID - 1); z++)
        for (int x = maxi(cx - 1, 0); x <= mini(cx + 1, BASE_GRID - 1); x++)
            if (g[z * BASE_GRID + x].base < MAX_BASES) return g[z * BASE_GRID + x].base;     /* all the same base: they touch */
    return NONE32;
}

int base_member(const sim *s, u32 b, u32 who) {
    if (b >= MAX_BASES || who >= MAX_PLAYERS || !s->bases[b].used) return 0;
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && s->pieces[i].base == b && s->pieces[i].owner == who) return 1;
    return 0;
}

/* Part of the building cost: to that player's bag, or onto the ground. */
static void refund(sim *s, const piece_def *d, float share, vec3 pos, u32 to) {
    for (int i = 0; i < d->cost_count; i++) {
        int n = (int)(d->cost[i].count * share);
        const int max = maxi(1, s->c->items[d->cost[i].item].stack_max);
        for (; n > 0; n -= max) {
            item_stack st = stack_make(s->c, d->cost[i].item, mini(n, max), 50);
            if (to < MAX_PLAYERS) player_give(s, to, st);
            else drop_stack(s, &st, pos);
        }
    }
}

void piece_destroy(sim *s, u32 i, u32 salvage_to) {
    if (!alive(s, i)) return;
    const piece p = s->pieces[i];
    const piece_def *d = &s->c->pieces[p.def];
    const int salvage = salvage_to < MAX_PLAYERS && s->players[salvage_to].used;
    piece_erase(s, i);
    if (salvage && !s->players[salvage_to].cheats.build_free) refund(s, d, 0.5f * clampf(p.hp / maxf(d->hp, 1), 0, 1), p.pos, salvage_to);
    sim_emit_by(s, salvage ? salvage_to : NOBODY, salvage ? EV_PIECE_REMOVED : EV_PIECE_COLLAPSED, p.pos, i, p.def, 0);
    s->structure_dirty = DIRTY;
}

static void piece_hurt(sim *s, u32 i, float hurt) {
    if (s->c->pieces[s->pieces[i].def].device == DEVICE_CLIMATE_CORE) return;       /* the goal of the game can't be lost */
    s->pieces[i].hp -= hurt;
    if (s->pieces[i].hp <= 0) piece_destroy(s, i, NOBODY);
}

void piece_damage(sim *s, u32 i, float hurt, damage_type type, u32 by) {
    if (!alive(s, i) || !(hurt > 0) || !may_break(s, by, i)) return;
    const float loss = hurt * (1 - clampf(s->c->pieces[s->pieces[i].def].resist[type], 0, 1));
    if (loss > 0) piece_hurt(s, i, loss);
}

/* --- commands --- */

static int refuse(sim *s, u32 who, const char *why) { sim_message(s, who, "%s", why); return 0; }

vec3 build_center(const sim *s, int def, vec3 pos) { return def >= 0 && def < s->c->piece_count ? piece_middle(&s->c->pieces[def], pos) : pos; }
vec3 piece_center(const sim *s, u32 i) { return alive(s, i) ? build_center(s, s->pieces[i].def, s->pieces[i].pos) : v3(0, 0, 0); }
float build_reach(const sim *s, u32 who, int def, vec3 pos) {
    const vec3 eye = player_eye(s, who);
    return minf(v3_dist(eye, pos), v3_dist(eye, build_center(s, def, pos)));
}
float piece_reach(const sim *s, u32 who, u32 i) { return alive(s, i) ? build_reach(s, who, s->pieces[i].def, s->pieces[i].pos) : 1e9f; }

static int in_reach(sim *s, u32 who, u32 i) {
    static_assert(PIECE_REACH == REACH + 1.5f && BUILD_REACH == REACH + 1, "the hands reach as far as the eye and a little more");
    if (!alive(s, i)) return 0;
    return piece_reach(s, who, i) < PIECE_REACH || refuse(s, who, "Too far away");
}

/* Takes `share` of the cost from the bag, all or nothing. */
static int pay(sim *s, u32 who, const piece_def *d, float share) {
    item_stack *const bag = s->players[who].bag;
    if (s->players[who].cheats.build_free) return 1;
    int need[COUNT(d->cost)];
    for (int i = 0; i < d->cost_count; i++) {
        need[i] = (int)ceilf(d->cost[i].count * share - 1e-4f);
        if (slots_count(bag, BAG_SLOTS, d->cost[i].item) < need[i]) {
            sim_message(s, who, "Needs %d %s", need[i], s->c->items[d->cost[i].item].name);
            return 0;
        }
    }
    for (int i = 0; i < d->cost_count; i++) slots_take(bag, BAG_SLOTS, d->cost[i].item, need[i]);
    return 1;
}

static int is_known(const sim *s, u32 who, const piece_def *d) {
    return d->research == NONE16 || s->players[who].known[d->research] == 1 || s->players[who].cheats.build_free;
}

static void cmd_build(sim *s, u32 who, const sim_cmd *cmd) {
    if (cmd->a >= (u32)s->c->piece_count) return;
    const piece_def *d = &s->c->pieces[cmd->a];
    if (!is_known(s, who, d)) { refuse(s, who, "Not researched yet"); return; }
    if (!d->cost_count && !s->players[who].cheats.build_free) { refuse(s, who, "Can't be built"); return; }
    const part p = part_make(d, cmd->pos, cmd->yaw);
    float stability;
    const char *why = placement_problem(s, who, &p, &stability);
    if (!why && build_reach(s, who, (int)cmd->a, p.pos) > BUILD_REACH) why = "Too far away";
    int i = 0;
    while (i < s->piece_top && s->pieces[i].used) i++;
    if (!why && i >= MAX_PIECES) why = "Too many pieces";
    if (why) { refuse(s, who, why); return; }
    piece *q = &s->pieces[i];
    const int top = s->piece_top;
    memset(q, 0, sizeof *q);
    q->def = (u16)cmd->a; q->used = 1; q->on = 1; q->device = NONE16; q->owner = (u16)who; q->base = NONE16;
    q->pos = cmd->pos; q->yaw = remainderf(cmd->yaw, 2 * PI_F);
    q->hp = d->hp; q->stability = stability; q->body = PHYS_NONE;
    s->piece_top = maxi(s->piece_top, i + 1);
    int dev = -1;
    if (d->device != DEVICE_NONE && (dev = device_create(s, i, d)) < 0) why = "Too many devices";
    if (why || !pay(s, who, d, 1)) {
        if (dev >= 0) device_remove(s, dev, q->pos);
        memset(q, 0, sizeof *q);
        q->def = q->device = q->owner = q->base = NONE16; q->body = PHYS_NONE;
        s->piece_top = top;
        if (why) refuse(s, who, why);
        return;
    }
    if (dev >= 0) q->device = (u16)dev;
    body_sync(s, i);
    base_join(s, i);
    s->structure_dirty = DIRTY;
    s->rooms_dirty = 1;
    s->players[who].stats.built++;
    skill_gain(s, who, SKILL_BUILDING, 0.25f);
    sim_emit_by(s, who, EV_PIECE_PLACED, q->pos, i, q->def, 0);
}

static void cmd_upgrade(sim *s, u32 who, u32 i) {
    if (!in_reach(s, who, i)) return;
    piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    if (d->upgrade_to >= s->c->piece_count) { refuse(s, who, "Can't be upgraded"); return; }
    const piece_def *u = &s->c->pieces[d->upgrade_to];
    if (u->shape != d->shape || u->device != d->device) { refuse(s, who, "Can't be upgraded"); return; }
    if (!is_known(s, who, u)) { refuse(s, who, "Not researched yet"); return; }
    const part next = part_make(u, p->pos, p->yaw);
    int found;
    if (support_at(s, &next, i, &found) <= MIN_STABILITY) { refuse(s, who, "Too heavy for its support"); return; }
    if (p->device != NONE16 && (u->slots != 0) != (d->slots != 0)) { refuse(s, who, "Can't be upgraded"); return; }
    if (!pay(s, who, u, 1)) return;
    if (p->device != NONE16 && u->slots) {
        container *c = &s->containers[s->devices[p->device].container];
        const int slots = mini(u->slots, CONTAINER_SLOTS);
        for (int k = slots; k < c->slots; k++) drop_stack(s, &c->slot[k], p->pos);
        c->slots = (u8)slots;
    }
    p->def = d->upgrade_to;
    p->hp = u->hp;
    if (p->body != PHYS_NONE) phys_remove(s->phys, p->body);
    p->body = PHYS_NONE;
    body_sync(s, i);
    s->structure_dirty = DIRTY;
    s->rooms_dirty = s->network_dirty = 1;
    skill_gain(s, who, SKILL_BUILDING, 0.4f);
    sim_emit_by(s, who, EV_PIECE_UPGRADED, p->pos, i, p->def, 0);
}

static void cmd_repair(sim *s, u32 who, u32 i) {
    if (!in_reach(s, who, i)) return;
    piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    const float missing = 1 - p->hp / maxf(d->hp, 1);
    if (missing < 0.005f) { refuse(s, who, "Nothing to repair"); return; }
    if (!pay(s, who, d, missing * 0.6f)) return;
    p->hp = d->hp;
    skill_gain(s, who, SKILL_BUILDING, 0.1f);
    sim_emit_by(s, who, EV_PIECE_UPGRADED, p->pos, i, p->def, 1);
}

static int anyone_at(const sim *s, const part *leaf, const box *b, int n) {
    for (u32 k = 0; k < (u32)s->player_top; k++)
        if (player_active(s, k) && hits_capsule(leaf, b, n, s->players[k].body.pos, 0.28f, 1.75f)) return 1;
    for (int k = 0; k < MAX_CREATURES; k++) {
        const creature *c = &s->creatures[k];
        if (c->used && c->mode != CM_DEAD && hits_capsule(leaf, b, n, c->body.pos, s->c->creatures[c->def].radius, s->c->creatures[c->def].height)) return 1;
    }
    return 0;
}

static void use_door(sim *s, u32 who, u32 i) {
    piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    const part frame = part_make(d, p->pos, p->yaw);
    if (p->open) {
        int n;
        const box *b = model_boxes(s->c, d, &n);
        const piece shut = { .pos = p->pos, .yaw = p->yaw };
        vec3 pos; float yaw;
        piece_pose(&shut, d, &pos, &yaw);
        const part leaf = part_make(d, pos, yaw);
        if (anyone_at(s, &leaf, b, n)) { refuse(s, who, "The door is blocked"); return; }
        p->open = 0;
    } else p->open = to_local(&frame, s->players[who].body.pos).z > 0 ? 1 : 2; /* swings away from whoever opens it */
    body_sync(s, i);
    s->rooms_dirty = 1;
    noise_at(s, p->pos, 6);
    sim_emit_by(s, who, EV_DOOR, p->pos, i, p->def, p->open != 0);
}

static void drink(sim *s, u32 who, u32 i, device *v) {
    survival *l = &s->players[who].life;
    if (v->water_stored < 0.05f) { refuse(s, who, "It is empty"); return; }
    if (l->water >= 99) { refuse(s, who, "You are not thirsty"); return; }
    const float litres = minf(minf(v->water_stored, 0.5f), (100 - l->water) / 80);        /* like a bottle: 0.5 l are 40 points */
    v->water_stored -= litres;
    l->water = minf(100, l->water + litres * 80);
    if (device_water_dirty(s, s->pieces[i].device)) {
        l->toxicity = minf(100, l->toxicity + litres * 16);
        l->infection = minf(100, l->infection + litres * 16);
    }
    sim_emit_by(s, who, EV_DRINK, s->pieces[i].pos, NONE32, NONE16, litres);
}

static void cmd_use(sim *s, u32 who, u32 i) {
    if (!in_reach(s, who, i)) return;
    player *me = &s->players[who];
    const piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    if (d->shape == SHAPE_DOOR) { use_door(s, who, i); return; }
    if (d->shape == SHAPE_DOORWAY) {                  /* the frame is easier to hit than the open leaf */
        u32 list[64];
        const int n = nearby_pieces(s, p->pos, 1, list, COUNT(list));
        for (int k = 0; k < n; k++) if (s->c->pieces[s->pieces[list[k]].def].shape == SHAPE_DOOR && v3_dist(s->pieces[list[k]].pos, p->pos) < TOL) { use_door(s, who, list[k]); return; }
        return;
    }
    if (p->device == NONE16) return;
    device *v = &s->devices[p->device];
    const sim_cmd toggle = { .kind = CMD_TOGGLE_DEVICE, .a = p->device };
    if (v->container == NONE16) switch (v->kind) {
    case DEVICE_SWITCH: case DEVICE_LIGHT: case DEVICE_HEATER: case DEVICE_COOLER: case DEVICE_AIR_FILTER: case DEVICE_ALARM: case DEVICE_SHIELD: network_command(s, who, &toggle); return;
    case DEVICE_TANK: case DEVICE_RAIN_COLLECTOR: case DEVICE_PURIFIER: drink(s, who, i, v); return;
    case DEVICE_BED:
        /* A bed is one player's: it is where they come back to life */
        for (u32 k = 0; k < (u32)s->player_top; k++)
            if (k != who && s->players[k].used && s->players[k].bed_piece == i) { refuse(s, who, "Somebody else sleeps here"); return; }
        if (me->bed_piece != i) sim_message(s, who, "You will wake up here");
        me->bed_piece = i;
        me->spawn = v3_add(p->pos, v3(0, 0.6f, 0));
        return;
    case DEVICE_CLIMATE_CORE: return;                 /* player.c repairs it */
    default: break;
    }
    me->open_device = p->device;
    me->open_container = v->container == NONE16 ? NONE32 : v->container;
}

void build_command(sim *s, u32 who, const sim_cmd *cmd) {
    switch (cmd->kind) {
    case CMD_BUILD: cmd_build(s, who, cmd); break;
    case CMD_UPGRADE_PIECE: cmd_upgrade(s, who, cmd->a); break;
    case CMD_REPAIR_PIECE: cmd_repair(s, who, cmd->a); break;
    case CMD_REMOVE_PIECE:
        if (!in_reach(s, who, cmd->a)) break;
        if (s->c->pieces[s->pieces[cmd->a].def].device == DEVICE_CLIMATE_CORE) refuse(s, who, "This has to stay");
        else if (!may_break(s, who, cmd->a)) refuse(s, who, "This is not yours");
        else piece_destroy(s, cmd->a, who);
        break;
    case CMD_USE_PIECE: cmd_use(s, who, cmd->a); break;
    case CMD_CLOSE: s->players[who].open_device = s->players[who].open_container = NONE32; break;
    default: network_command(s, who, cmd); break;
    }
}

/* --- per tick --- */

static void weather_wear(sim *s) {
    const weather *w = &s->weather;
    const float dt = WEAR_PERIOD * SIM_DT;
    const float sky = (w->acid * 0.001f + w->dust * 0.0002f + clampf((w->wind - 14) / 20, 0, 1) * 0.0003f) * dt;   /* share of the full hp */
    const float level = w->flood > 0 ? SEA_LEVEL + w->flood : -1e9f;
    if (sky <= 0 && w->flood <= 0) return;
    for (int i = (int)(s->tick % WEAR_PERIOD); i < s->piece_top; i += WEAR_PERIOD) {
        if (!s->pieces[i].used) continue;
        const piece_def *d = &s->c->pieces[s->pieces[i].def];
        float wear = s->pieces[i].pos.y < level ? 0.0005f * dt : 0;
        if (sky > 0 && !roof_above(s, v3_add(s->pieces[i].pos, v3(0, 0.05f, 0)), s->pieces[i].body)) wear += sky;
        wear *= d->hp * (1 - clampf(d->weather_resist, 0, 1));
        if (wear > 0) piece_hurt(s, i, wear);
    }
}

static void collapse_some(sim *s) {
    int left = 0, budget = 6;
    for (int i = 0; i < s->piece_top; i++) left += s->pieces[i].used && s->pieces[i].stability <= MIN_STABILITY;
    budget = maxi(budget, left / 8);                  /* a big tower takes about half a second */
    for (int i = 0; i < s->piece_top && budget > 0; i++) {
        const piece p = s->pieces[i];
        if (!p.used || p.stability > MIN_STABILITY) continue;
        const piece_def *d = &s->c->pieces[p.def];
        piece_erase(s, i);
        refund(s, d, 0.3f, p.pos, NOBODY);
        sim_emit(s, EV_PIECE_COLLAPSED, p.pos, i, p.def, 1);
        budget--; left--;
    }
    if (left <= 0) s->structure_dirty = 0;
}

void build_tick(sim *s) {
    if (!s->cheats.no_weather) weather_wear(s);
    if (s->structure_dirty == COLLAPSING) collapse_some(s);
    else if (s->structure_dirty) {
        for (int i = 0; i < s->piece_top; i++)        /* after loading bodies are missing */
            if (s->pieces[i].used && s->pieces[i].body == PHYS_NONE) body_sync(s, i);
        s->structure_dirty = stability_solve(s) ? COLLAPSING : 0;
    }
}
