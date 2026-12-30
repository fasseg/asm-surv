/* Base building: snapping, placement rules, building commands, stability, collapse and weather wear. */
#include "sim/sim.h"
#include "world/caves.h"
#include <stdlib.h>

#define REACH 6.0f
#define TAKE_BACK (120u * SIM_HZ)  /* so long a piece counts as misplaced and comes back whole */
#define MODULE 3.0f
#define STOREY 3.0f
#define FOUNDATION_DEPTH 1.5f
#define TOL 0.12f                  /* how exact two pieces must meet to count as joined */
#define MIN_STABILITY 0.01f
#define VERTICAL_LOSS 0.1f         /* times the load a piece takes from the strength of what it stands on */
#define SIDE_LOSS 2.0f             /* the same when it hangs on sideways: wood spans 3 modules from a wall, composite 10 */
enum { WEAR_PERIOD = 600 };        /* ticks between two weather checks of one piece */
enum { DIRTY = 1, WORK = 2 };      /* values of structure_dirty: everything is to be looked at; the groups marked in build_work are */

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
    return fabsf(pos.y - terrain_floor(s->ground, pos)) < 0.35f;
}
/* Props may also stand on or hang from ruins. */
static int touches_ruin(const sim *s, const piece_def *d, vec3 pos) {
    if (d->shape != SHAPE_PROP) return 0;
    u32 hit;
    return phys_sphere(s->phys, v3_add(pos, v3(0, 0.1f, 0)), 0.25f, BODY_BIT(BODY_PROP), &hit, 1) > 0;
}

/* Stability is worked out for one group of pieces at a time. Alone in the world that is everything there is; on a server
 * it is one base, which is all that can hang together (BASE_CELL), and the world's own piece is a group of its own that
 * also carries whatever stands on it in the others. A group that changed is solved again from the ground up, on a copy
 * taken when the solve begins and SOLVE_BUDGET pieces a tick: a house of some hundred pieces within the tick, the
 * largest base there can be in about a second. Until then the old values hold, and nobody can tell. */
enum { SOLVE_BUDGET = 1024, FALL_MOST = 64, FALL_TICK = 96 };  /* pieces settled a tick; pieces that fall a tick, of one group and of all */
enum { CLEAN, UNSOLVED, FALLING };
enum { CORE_GROUP = MAX_BASES, GROUPS };
#define HASH_CELL 3.5f             /* longer than any joint, so that 27 cells hold all neighbours */

typedef struct build_work {
    u8 state[GROUPS];
    u32 left[GROUPS], from[GROUPS];/* falling: how many loose pieces are left, and the first slot one may be in */
    int busy, high;                /* groups that are not CLEAN, and one past the highest base among them */
    int whole;                     /* how the groups were made: 1 = group 0 is everything */
    int turn;                      /* the group to look at first: they take turns */
    /* The solve under way */
    int solving, again;            /* its group or -1; again: that group changed since the copy was taken */
    int n, cap, heap_n, round, mask;
    u32 *index, *heap;             /* index: the piece each entry stands for, in rising order */
    part *p; float *value; u8 *done, *own; i32 (*cell)[3]; i32 *next, *head; int *slot;
} build_work;

static int whole(const sim *s) { return !s->rules.online; }
static u32 group_of(const sim *s, u32 i) { return whole(s) ? 0 : s->pieces[i].base < MAX_BASES ? s->pieces[i].base : CORE_GROUP; }

static build_work *work(sim *s) {
    if (s->build_work) return s->build_work;
    build_work *w = s->build_work = calloc(1, sizeof *w);
    if (!w) die("out of memory");
    w->solving = -1;
    w->whole = whole(s);
    return w;
}
void build_forget(sim *s) {
    build_work *w = s->build_work;
    if (!w) return;
    free(w->index); free(w->heap); free(w->p); free(w->value); free(w->done); free(w->own); free(w->cell); free(w->next); free(w->head); free(w->slot);
    free(w);
    s->build_work = 0;
}
int build_settled(const sim *s, u32 base) {
    if (s->structure_dirty == DIRTY) return 0;
    const build_work *w = s->build_work;
    return !w || !w->busy || (base < GROUPS && w->state[whole(s) ? 0 : base] == CLEAN);
}

/* Pieces of this group came, went or changed. */
static void unsettle(sim *s, u32 g) {
    if (s->structure_dirty == DIRTY) return;     /* everything is looked at anyway */
    build_work *w = work(s);
    if (w->whole != whole(s) || g >= GROUPS) { s->structure_dirty = DIRTY; return; }
    if (w->solving == (int)g) w->again = 1;
    if (w->state[g] == CLEAN) w->busy++;
    w->state[g] = UNSOLVED;
    if (g < MAX_BASES) w->high = maxi(w->high, (int)g + 1);
    s->structure_dirty = WORK;
}

static u32 cell_hash(int x, int y, int z) { return hash_u32((u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)z * 83492791u); }

static void heap_up(build_work *w, int k) {
    const u32 v = w->heap[k];
    while (k && w->value[w->heap[(k - 1) / 2]] < w->value[v]) { w->heap[k] = w->heap[(k - 1) / 2]; w->slot[w->heap[k]] = k; k = (k - 1) / 2; }
    w->heap[k] = v; w->slot[v] = k;
}
static u32 heap_pop(build_work *w) {
    const u32 top = w->heap[0], v = w->heap[--w->heap_n];
    int k = 0;
    for (;;) {
        int m = 2 * k + 1;
        if (m >= w->heap_n) break;
        if (m + 1 < w->heap_n && w->value[w->heap[m + 1]] > w->value[w->heap[m]]) m++;
        if (w->value[w->heap[m]] <= w->value[v]) break;
        w->heap[k] = w->heap[m]; w->slot[w->heap[k]] = k; k = m;
    }
    w->heap[k] = v; w->slot[v] = k;
    return top;
}
static void offer(build_work *w, u32 i, float value) {
    if (w->done[i] || value <= MIN_STABILITY || value <= w->value[i]) return;
    w->value[i] = value;
    if (w->slot[i] < 0) { w->slot[i] = w->heap_n; w->heap[w->heap_n++] = i; }
    heap_up(w, w->slot[i]);
}

/* Is piece i one that group g answers for? */
static int member(const sim *s, const build_work *w, u32 g, u32 i) {
    return w->whole || (s->pieces[i].base < MAX_BASES ? s->pieces[i].base == g : g == CORE_GROUP);
}

/* The copy a solve works on: the group's pieces, and the world's own as something to stand on. Returns what it cost. */
static int solve_begin(sim *s, build_work *w, u32 g) {
    int n = 0;
    for (int i = 0; i < s->piece_top; i++) n += s->pieces[i].used && (member(s, w, g, (u32)i) || s->pieces[i].base >= MAX_BASES);
    if (n > w->cap) {
        w->cap = maxi(n, w->cap * 2);
        const size_t c = (size_t)w->cap;
        w->index = realloc(w->index, c * sizeof *w->index); w->heap = realloc(w->heap, c * sizeof *w->heap); w->p = realloc(w->p, c * sizeof *w->p);
        w->value = realloc(w->value, c * sizeof *w->value); w->done = realloc(w->done, c); w->own = realloc(w->own, c);
        w->cell = realloc(w->cell, c * sizeof *w->cell); w->next = realloc(w->next, c * sizeof *w->next); w->slot = realloc(w->slot, c * sizeof *w->slot);
        if (!w->index || !w->heap || !w->p || !w->value || !w->done || !w->own || !w->cell || !w->next || !w->slot) die("out of memory");
    }
    int mask = 1023;
    while (mask + 1 < n && mask < 0xffff) mask = mask * 2 + 1;
    if (mask != w->mask || !w->head) { w->head = realloc(w->head, ((size_t)mask + 1) * sizeof *w->head); if (!w->head) die("out of memory"); }
    w->mask = mask;
    memset(w->head, 0xff, ((size_t)mask + 1) * sizeof *w->head);
    w->n = w->heap_n = w->round = w->again = 0;
    w->solving = (int)g;
    for (int i = 0; i < s->piece_top; i++) {
        if (!s->pieces[i].used) continue;
        const int own = member(s, w, g, (u32)i);
        if (!own && s->pieces[i].base < MAX_BASES) continue;
        const int k = w->n++;
        w->index[k] = (u32)i; w->own[k] = (u8)own;
        w->p[k] = part_of(s, (u32)i);
        w->value[k] = 0; w->done[k] = 0; w->slot[k] = -1;
        const vec3 p = w->p[k].pos;
        w->cell[k][0] = (i32)floorf(p.x / HASH_CELL); w->cell[k][1] = (i32)floorf(p.y / HASH_CELL); w->cell[k][2] = (i32)floorf(p.z / HASH_CELL);
        const u32 h = cell_hash(w->cell[k][0], w->cell[k][1], w->cell[k][2]) & (u32)mask;
        w->next[k] = w->head[h]; w->head[h] = k;
        if (stands_on_ground(s, w->p[k].d, p)) offer(w, (u32)k, 1);
    }
    return n / 8 + s->piece_top / 64;
}

/* From the ground up, strongest first, so every piece is settled once: `budget` of them now. Returns 1 when all are. */
static int solve_some(sim *s, build_work *w, int *budget) {
    for (;;) {
        while (w->heap_n) {
            if (--*budget < 0) return 0;
            const u32 a = heap_pop(w);
            w->done[a] = 1;
            const i32 *ca = w->cell[a];
            for (int y = ca[1] - 1; y <= ca[1] + 1; y++) for (int z = ca[2] - 1; z <= ca[2] + 1; z++) for (int x = ca[0] - 1; x <= ca[0] + 1; x++)
                for (i32 b = w->head[cell_hash(x, y, z) & (u32)w->mask]; b >= 0; b = w->next[b]) {
                    if (w->done[b] || w->cell[b][0] != x || w->cell[b][1] != y || w->cell[b][2] != z) continue;
                    const vec3 d = v3_sub(w->p[b].pos, w->p[a].pos);
                    if (v3_dot(d, d) > 4.5f * 4.5f) continue;
                    const int rel = relation(s->c, &w->p[a], &w->p[b]);
                    if (rel) offer(w, (u32)b, carry(w->p[a].d, w->value[a], w->p[b].d, rel));
                }
        }
        if (w->round++) return 1;
        /* The few props left over may stand in ruins, and carry others in turn. */
        for (int k = 0; k < w->n; k++) if (!w->done[k] && touches_ruin(s, w->p[k].d, w->p[k].pos)) offer(w, (u32)k, 1);
    }
}

/* What the solve found goes to the pieces that are still what they were when it began. */
static void solve_end(sim *s, build_work *w) {
    const u32 g = (u32)w->solving;
    u32 loose = 0;
    for (int k = 0; k < w->n; k++) {
        piece *p = &s->pieces[w->index[k]];
        const part *was = &w->p[k];
        if (!w->own[k] || !p->used || &s->c->pieces[p->def] != was->d || p->pos.x != was->pos.x || p->pos.y != was->pos.y || p->pos.z != was->pos.z || p->yaw != was->yaw) continue;
        p->stability = w->done[k] ? w->value[k] : 0;
        loose += !w->done[k];
    }
    w->solving = -1;
    if (w->again) return;                        /* it changed meanwhile: once more, when its turn comes */
    w->state[g] = loose ? FALLING : CLEAN;
    w->left[g] = loose; w->from[g] = 0;
    w->busy -= !loose;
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
    int n;
    const box *boxes = model_boxes(s->c, d, &n);
    piece planned = { .pos = p->pos, .yaw = p->yaw };
    vec3 pos; float yaw;
    piece_pose(&planned, d, &pos, &yaw);
    /* A cave is nobody's house: a fire, a bed on the floor and a box are what one keeps there. Nor does anything reach
     * into it from the hill */
    if (s->ground->cave_count && strcmp(d->id, "campfire") && strcmp(d->id, "bed_roll") && strcmp(d->id, "chest_wood")) {
        int in = cave_in(s->ground, v3_add(p->pos, v3(0, 0.3f, 0))) >= 0;
        for (int i = 0; i < n && !in; i++) in = cave_touches(s->ground, v3_add(pos, yaw_rotate(boxes[i].center, yaw)), boxes[i].half, yaw) >= 0;
        if (in) return "Not in a cave";
    }
    const float land = terrain_floor(s->ground, p->pos);
    if (is_plate(d)) {
        float lo, hi;
        ground_range(s, p, &lo, &hi);
        if (hi > p->pos.y + 0.02f) return "Ground is too high";
        if (d->shape == SHAPE_FOUNDATION && lo < p->pos.y - FOUNDATION_DEPTH - 0.05f) return "Ground is too low";
    } else if (d->shape == SHAPE_PROP) {
        if (land > p->pos.y + 0.35f) return "Below the ground";
        if (d->needs_ground && fabsf(p->pos.y - land) > 0.35f) return "Must stand on the ground";
    }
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
    for (int i = 0; i < s->creature_top; i++) {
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

typedef struct socket { vec3 pos; float yaw, score; int far; } socket;
enum { SPIN_ANY, SPIN_FLIP, SPIN_FIXED, SPIN_SIDE };             /* SPIN_SIDE: this way round, or the other at every second turn of 90 degrees */
/* wall: the one the aim is on. list, n: the pieces around */
typedef struct snapper { const piece_def *d; vec3 origin, dir, aim; float reach_t, yaw; int on_piece, n; const piece *wall; const u32 *list; socket best[12]; int count; } snapper;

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
    float most = 1.9f;
    if (q->d->shape == SHAPE_FOUNDATION) {
        /* The side they look at, over whatever they stand next to: where the view meets the height of the plate */
        const float t = q->dir.y < -0.05f ? (k.pos.y - q->origin.y) / q->dir.y : -1;
        const vec3 at = t > 0 && t < q->reach_t ? v3_mad(q->origin, q->dir, t) : q->aim;
        const vec3 out = v3_mul(v3_sub(k.pos, base->pos), 1 / MODULE);
        k.score = 1 + hypotf(at.x - k.pos.x, at.z - k.pos.z) - (out.x * q->dir.x + out.z * q->dir.z);     /* from the middle of a plate: onwards */
        most = q->on_piece ? 1 + MODULE + 0.3f : 1 + 1.9f;
    }
    else if (q->wall && is_wall(q->d) && is_plate(base->d)) most = MODULE + 0.9f;     /* there is one already: on to the edges beside it */
    const float off = minf(v3_dist(q->origin, k.pos), v3_dist(q->origin, middle));
    k.far = off > BUILD_REACH - 0.1f;
    if (k.score > most || (q->d->shape != SHAPE_FOUNDATION && off > REACH)) return;
    if (spin == SPIN_SIDE) k.yaw += (float)(lroundf(q->yaw / (PI_F * 0.5f)) & 1) * PI_F;
    else if (spin != SPIN_FIXED) {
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

/* Whether they look at the upper edge of the wall at this place or over it: only then the next one goes on top */
static int looks_over(const snapper *q, vec3 wall) {
    const float flat = hypotf(q->dir.x, q->dir.z), away = hypotf(wall.x - q->origin.x, wall.z - q->origin.z);
    return q->origin.y + (flat > 0.01f ? q->dir.y / flat * away : q->dir.y * 100) > wall.y + STOREY - 0.6f;
}
/* Whoever aims at a wall means the outer edges beside it: not one between two plates, which parts a room, nor another storey */
static int edge_meant(const sim *s, const snapper *q, const part *a, vec3 side) {
    if (!q->wall) return 1;
    if (fabsf(a->pos.y - q->wall->pos.y) > 1.5f) return a->pos.y > q->wall->pos.y && looks_over(q, q->wall->pos);
    const vec3 at = to_world(a, v3_mul(side, MODULE));
    for (int i = 0; i < q->n; i++) {
        const piece *const p = &s->pieces[q->list[i]];
        if (is_plate(&s->c->pieces[p->def]) && v3_dist(p->pos, at) < 0.3f) return 0;
    }
    return 1;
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
        /* The outside of a wall, its local +z, looks away from the floor it stands on */
        if (is_plate(o)) for (int i = 0; i < 4; i++) {
            const vec3 to = v3(side[i][0], 0, side[i][1]);
            if (edge_meant(s, q, a, to)) socket_add(q, a, v3_mul(to, 1.5f), atan2f(to.x, to.z), SPIN_SIDE);
        }
        if (is_full_wall(o) && looks_over(q, a->pos)) socket_add(q, a, v3(0, STOREY, 0), 0, SPIN_SIDE);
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
    } else if (d->shape == SHAPE_DOOR && o->shape == SHAPE_DOORWAY) socket_add(q, a, v3(0, 0, 0), 0, SPIN_SIDE);
}

static void finish(const sim *s, u32 who, const piece_def *d, placement *out) {
    const part p = part_make(d, out->pos, out->yaw);
    out->why = placement_problem(s, who, &p, &out->stability);
    if (!out->why) out->why = claim_problem(s, who, p.pos, (int)(d - s->c->pieces));
    out->ok = !out->why;
    if (!out->why) out->why = "";
}

/* Furniture that touches a wall or another piece is moved clear of it, the shortest way and by half its size at most:
 * so it goes into a corner without aiming to the centimetre. Returns whether it moved. */
static int slide_clear(const sim *s, const piece_def *d, vec3 *pos, float yaw) {
    int n, moved = 0;
    const box *boxes = model_boxes(s->c, d, &n);
    for (int round = 0; round < 6; round++) {
        u32 bodies[64];
        const int hits = n ? phys_overlap(s->phys, *pos, yaw, boxes, n, BODY_BIT(BODY_PIECE), 0.03f, bodies, COUNT(bodies)) : 0;
        const phys_body *b = 0;
        for (int i = 0; i < hits && i < (int)COUNT(bodies) && !b; i++) {
            const phys_body *const k = phys_get(s->phys, bodies[i]);
            if (alive(s, k->owner) && !(s->c->pieces[s->pieces[k->owner].def].shape == SHAPE_DOOR && s->pieces[k->owner].open)) b = k;
        }
        if (!b) return moved;
        int m;
        const piece_def *const o = &s->c->pieces[s->pieces[b->owner].def];
        const box *const theirs = model_boxes(s->c, o, &m);
        const part self = part_make(d, *pos, yaw), other = part_make(o, b->pos, b->yaw);
        float need[4] = { 0 };                                   /* to +x, -x, +z, -z of the other */
        for (int i = 0; i < n; i++) {
            float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
            for (int c = 0; c < 4; c++) {
                const vec3 l = to_local(&other, to_world(&self, v3_add(boxes[i].center, v3(c & 1 ? boxes[i].half.x : -boxes[i].half.x, 0, c & 2 ? boxes[i].half.z : -boxes[i].half.z))));
                lo[0] = minf(lo[0], l.x); hi[0] = maxf(hi[0], l.x); lo[1] = minf(lo[1], l.z); hi[1] = maxf(hi[1], l.z);
            }
            const float y = pos->y + boxes[i].center.y - b->pos.y;
            for (int k = 0; k < m; k++) {
                const vec3 c = theirs[k].center, h = theirs[k].half;
                if (fabsf(y - c.y) >= boxes[i].half.y + h.y - 0.03f) continue;
                if (lo[1] < c.z + h.z && hi[1] > c.z - h.z) { need[0] = maxf(need[0], c.x + h.x - lo[0]); need[1] = maxf(need[1], hi[0] - c.x + h.x); }
                if (lo[0] < c.x + h.x && hi[0] > c.x - h.x) { need[2] = maxf(need[2], c.z + h.z - lo[1]); need[3] = maxf(need[3], hi[1] - c.z + h.z); }
            }
        }
        int way = 0;
        for (int i = 1; i < 4; i++) if (need[i] < need[way]) way = i;
        vec3 lo, hi;
        model_bounds(s->c, d, &lo, &hi);
        if (need[way] <= 0 || need[way] > 0.5f * maxf(hi.x - lo.x, hi.z - lo.z) + 0.1f) return 0;
        const float by = (need[way] + 0.01f) * (way & 1 ? -1.0f : 1.0f);
        *pos = to_world(&(part){ .pos = *pos, .s = other.s, .c = other.c }, way < 2 ? v3(by, 0, 0) : v3(0, 0, by));
        moved = 1;
    }
    return 0;
}
/* Where furniture was meant to stand, or right next to it */
static void settle(const sim *s, u32 who, const piece_def *d, placement *out) {
    finish(s, who, d, out);
    placement aside = *out;
    if (out->ok || !slide_clear(s, d, &aside.pos, aside.yaw)) return;
    ray_hit down;                                                /* the floor may be another there */
    const u32 kinds = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP);
    if (!phys_raycast(s->phys, v3_add(aside.pos, v3(0, 0.3f, 0)), v3(0, -1, 0), 0.6f, kinds, PHYS_NONE, &down)) return;
    aside.pos = down.pos;
    finish(s, who, d, &aside);
    if (aside.ok) *out = aside;
}

static void place_prop(const sim *s, u32 who, const piece_def *d, const ray_hit *hit, int has_hit, vec3 far_point, placement *out) {
    const u32 kinds = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP);
    vec3 lo, hi, from = far_point;
    model_bounds(s->c, d, &lo, &hi);
    if (has_hit) {
        if (hit->normal.y > 0.7f) { out->pos = hit->pos; settle(s, who, d, out); return; }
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
    if (phys_raycast(s->phys, v3_add(from, v3(0, 0.05f, 0)), v3(0, -1, 0), REACH, kinds, PHYS_NONE, &down)) { out->pos = down.pos; settle(s, who, d, out); return; }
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
    q.on_piece = has_hit && hit.kind == BODY_PIECE;
    out->pos = q.aim;
    if (d->shape == SHAPE_PROP) {
        place_prop(s, who, d, &hit, has_hit, q.aim, out);
        if (out->ok && v3_dist(origin, out->pos) > REACH + 0.5f) { out->ok = 0; out->why = "Too far away"; }
        return;
    }
    u32 list[256];
    const int n = nearby_pieces(s, v3_mad(origin, dir, q.reach_t * 0.5f), q.reach_t * 0.5f + 4.5f, list, COUNT(list));
    if (q.on_piece && alive(s, hit.owner) && is_wall(&s->c->pieces[s->pieces[hit.owner].def])) q.wall = &s->pieces[hit.owner];
    q.list = list; q.n = n;
    for (int i = 0; i < n; i++) {
        const part a = part_of(s, list[i]);
        if (a.d->shape != SHAPE_PROP) sockets_of(s, &q, &a, stands_on_ground(s, a.d, a.pos));
    }
    for (int i = 0; i < q.count; i++) {
        placement p = { .pos = q.best[i].pos, .yaw = q.best[i].yaw, .why = "Too far away" };
        if (!q.best[i].far) finish(s, who, d, &p);
        if (!i || p.ok) *out = p;
        /* A foundation stays at the side they look at, whatever is wrong with it: another one would only puzzle them */
        if (p.ok || (d->shape == SHAPE_FOUNDATION && strcmp(p.why, "Already built here") != 0)) { *out = p; return; }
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

/* What falls with a piece: everything it carries, straight or by way of others, that nothing else holds well enough.
 * Those are few next to the whole base, so this looks at them alone, against the stability of what stays. */
int build_rests(const sim *s, u32 gone) {
    enum { MOST = 1024, JOINTS = 24 };
    typedef struct joint { u16 from; u8 rel; } joint;
    if (!alive(s, gone)) return 0;
    struct { u16 at[MAX_PIECES]; u32 index[MOST]; float value[MOST]; joint joints[MOST][JOINTS]; u8 count[MOST]; } *const w = malloc(sizeof *w);
    if (!w) die("out of memory");
    memset(w->at, 0xff, sizeof w->at);                           /* piece: its place in index, or NONE16 */
    int n = 1, loose = 0;
    w->index[0] = gone; w->at[gone] = 0;
    for (int i = 0; i < n; i++) {                                /* everything that hangs on it in some way */
        const part a = part_of(s, w->index[i]);
        u32 list[256];
        const int near_by = nearby_pieces(s, a.pos, 4.5f, list, COUNT(list));
        for (int k = 0; k < near_by && n < MOST; k++) {
            const part b = part_of(s, list[k]);
            if (w->at[list[k]] != NONE16 || !relation(s->c, &a, &b) || stands_on_ground(s, b.d, b.pos) || touches_ruin(s, b.d, b.pos)) continue;
            w->at[list[k]] = (u16)n;
            w->index[n++] = list[k];
        }
    }
    for (int i = 1; i < n; i++) {
        const part b = part_of(s, w->index[i]);
        w->value[i] = 0; w->count[i] = 0;
        u32 list[256];
        const int near_by = nearby_pieces(s, b.pos, 4.5f, list, COUNT(list));
        for (int k = 0; k < near_by; k++) {
            if (list[k] == gone || list[k] == w->index[i]) continue;
            const part a = part_of(s, list[k]);
            const int rel = relation(s->c, &a, &b);
            if (!rel) continue;
            const u16 at = w->at[list[k]];
            if (at == NONE16) w->value[i] = maxf(w->value[i], carry(a.d, s->pieces[list[k]].stability, b.d, rel));
            else if (w->count[i] < JOINTS) w->joints[i][w->count[i]++] = (joint){ at, (u8)rel };
        }
    }
    for (int again = 1; again;) {
        again = 0;
        for (int i = 1; i < n; i++) for (int k = 0; k < w->count[i]; k++) {
            const joint j = w->joints[i][k];
            if (w->value[j.from] <= MIN_STABILITY) continue;
            const float v = carry(&s->c->pieces[s->pieces[w->index[j.from]].def], w->value[j.from], &s->c->pieces[s->pieces[w->index[i]].def], j.rel);
            if (v > w->value[i] + 1e-5f) { w->value[i] = v; again = 1; }
        }
    }
    for (int i = 1; i < n; i++) loose += w->value[i] <= MIN_STABILITY;
    free(w);
    return loose;
}

/* --- creating and removing --- */

static void drop_stack(sim *s, item_stack *st, vec3 pos) {
    if (!stack_empty(st)) drop_spawn(s, *st, v3_add(pos, v3(rng_range(&s->rng, -0.4f, 0.4f), 0.5f, rng_range(&s->rng, -0.4f, 0.4f))), v3(0, 1, 0));
    *st = EMPTY_STACK;
}

static int device_create(sim *s, u32 pi, const piece_def *d) {
    int di = s->device_free, ci = -1;
    while (di < s->device_top && s->devices[di].used) di++;
    s->device_free = di;
    if (di >= MAX_DEVICES) return -1;
    if (d->slots && (ci = container_slot(s)) < 0) return -1;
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
    stock_built(s, (u32)di);
    return di;
}

static void device_remove(sim *s, u32 di, vec3 pos) {
    device *v = &s->devices[di];
    stock_gone(s, di, pos);
    if (v->container != NONE16) {
        container *c = &s->containers[v->container];
        for (int i = 0; i < c->slots; i++) drop_stack(s, &c->slot[i], pos);
        container_closed(s, v->container);
        c->used = 0;
        s->container_free = mini(s->container_free, v->container);
    }
    for (int i = 0; i < QUEUE_LEN; i++) if (v->queue[i].count) for (int k = 0; k < 6; k++) drop_stack(s, &v->queue[i].inputs[k], pos);
    for (int i = 0; i < s->link_top; i++) if (s->links[i].used && (s->links[i].a == di || s->links[i].b == di)) s->links[i].used = 0;
    for (int i = 0; i < s->player_top; i++) if (s->players[i].open_device == di) s->players[i].open_device = NONE32;
    if (v->kind == DEVICE_BED && v->user) person_bed(s, v->user - 1u, NONE32);      /* also somebody who is away */
    v->used = 0;
    s->device_free = mini(s->device_free, (int)di);
    s->network_dirty = 1;
}

int container_slot(sim *s) {
    int i = maxi(s->container_free, s->layout ? s->layout->loot_count : 0);
    while (i < MAX_CONTAINERS && s->containers[i].used) i++;
    s->container_free = i;
    return i < MAX_CONTAINERS ? i : -1;
}

/* Removes the piece and everything that hangs on it. The caller reports it and marks the structure. */
static void piece_erase(sim *s, u32 i) {
    piece *p = &s->pieces[i];
    if (p->owner < MAX_PEOPLE && s->people[p->owner].pieces) { s->people[p->owner].pieces--; s->people[p->owner].devices -= p->device != NONE16 && s->people[p->owner].devices; }
    for (u32 k = 0; k < (u32)s->player_top; k++) if (s->players[k].bed_piece == i) {      /* no bed, no place to wake up in */
        s->players[k].bed_piece = NONE32;
        s->players[k].spawn = player_shore(s, NOBODY);
        if (player_active(s, k)) sim_message(s, k, "Your bed is gone. You will wake up at the old camp");
    }
    if (p->device != NONE16) device_remove(s, p->device, p->pos);
    if (p->body != PHYS_NONE) phys_remove(s->phys, p->body);
    for (int k = 0; k < s->creature_top; k++) if (s->creatures[k].target_piece == i) s->creatures[k].target_piece = NONE32;      /* the next piece gets this number */
    rooms_changed(s, p->base);
    base_leave(s, i);
    memset(p, 0, sizeof *p);
    p->def = p->device = p->owner = p->base = NONE16;
    p->body = PHYS_NONE;
    s->piece_free = mini(s->piece_free, (int)i);
    while (s->piece_top && !s->pieces[s->piece_top - 1].used) s->piece_top--;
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

void base_end(sim *s, u32 b) {
    if (b >= MAX_BASES) return;
    s->bases[b] = (base_state){ 0 };
    while (s->base_top > 0 && !s->bases[s->base_top - 1].used) s->base_top--;
}

static void base_merge(sim *s, u32 to, u32 from) {
    base_state *a = &s->bases[to], *b = &s->bases[from];
    base_cell *g = cells(s);
    unsettle(s, to); unsettle(s, from);          /* what was in two groups is in one */
    rooms_joined(s, to, from);
    for (int i = 0; i < s->piece_top; i++)
        if (s->pieces[i].used && s->pieces[i].base == from) { s->pieces[i].base = (u16)to; g[cell_of(s->pieces[i].pos)].base = (u16)to; }
    for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].base == from) s->creatures[i].base = (u16)to;
    a->pieces += b->pieces;
    if (!a->holder) a->holder = b->holder;
    a->changed = (u32)s->tick;
    /* One raid at most: the one that is further along goes on, with its strength */
    if (b->raid > a->raid) { a->raid = b->raid; a->who = b->who; a->heat = b->heat; a->timer = b->timer; a->pos = b->pos; }
    else if (!a->raid) a->heat = maxf(a->heat, b->heat);
    base_end(s, from);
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
        if (to == NONE32) return;                     /* cannot be while bases end with their last piece: see MAX_BASES */
        s->bases[to] = (base_state){ .used = 1, .who = NOBODY, .pos = p->pos };
        s->base_top = maxi(s->base_top, (int)to + 1);
    }
    p->base = (u16)to;
    if (!s->bases[to].holder && p->owner < MAX_PEOPLE) s->bases[to].holder = (u16)(p->owner + 1);    /* whoever builds first on free ground */
    s->bases[to].changed = (u32)s->tick;         /* this piece's number may have been another's a moment ago */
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
    if (!b->pieces && b->raid == RAID_NONE) base_end(s, (u32)(b - s->bases));   /* a raid that is on ends first: creatures.c */
}

/* Bases from nothing but where the pieces stand. What base 0 knew (heat, a raid on its way) stays with the pieces around
 * the one who may be raided, and those stay base 0: raiders keep their aim. */
void bases_rebuild(sim *s) {
    const base_state old = s->bases[0];
    memset(s->bases, 0, sizeof s->bases);
    free(s->base_cells);
    s->base_cells = 0;
    s->base_top = 1;
    s->structure_dirty = DIRTY;                  /* the groups are others now */
    rooms_changed(s, NONE32);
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
    for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].raid) s->creatures[i].base = 0;
}

u32 base_at(const sim *s, vec3 pos) {
    if (!s->rules.online) return 0;
    const base_cell *g = cells((sim *)s);        /* made when first asked for: nothing of the state changes */
    const int at = cell_of(pos), cx = at % BASE_GRID, cz = at / BASE_GRID;
    if (g[at].base < MAX_BASES) return g[at].base;
    for (int z = maxi(cz - 1, 0); z <= mini(cz + 1, BASE_GRID - 1); z++)
        for (int x = maxi(cx - 1, 0); x <= mini(cx + 1, BASE_GRID - 1); x++)
            if (g[z * BASE_GRID + x].base < MAX_BASES) return g[z * BASE_GRID + x].base;     /* all the same base: they touch */
    return NONE32;
}

int base_member(const sim *s, u32 b, u32 who) {
    const u32 me = person_of(s, who);
    if (b >= MAX_BASES || me >= MAX_PEOPLE || !s->bases[b].used) return 0;
    if (s->rules.online) return friends(s, me, base_holder(s, b));
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && s->pieces[i].base == b && s->pieces[i].owner == me) return 1;
    return 0;
}

int base_claims(const sim *s, vec3 pos, u32 me, u32 least, u32 *out, int max, u32 *near) {
    *near = NOBODY;
    if (!s->rules.online) return 0;
    const base_cell *g = cells((sim *)s);
    const int at = cell_of(pos), cx = at % BASE_GRID, cz = at / BASE_GRID;
    int n = 0;
    for (int z = maxi(cz - 2, 0); z <= mini(cz + 2, BASE_GRID - 1); z++)
        for (int x = maxi(cx - 2, 0); x <= mini(cx + 2, BASE_GRID - 1); x++) {
            const u32 b = g[z * BASE_GRID + x].base;
            if (b >= MAX_BASES) continue;
            if (abs(z - cz) <= 1 && abs(x - cx) <= 1) {                 /* base_join would put the piece into this one */
                int k = 0;
                while (k < n && out[k] != b) k++;
                if (k == n && n < max) out[n++] = b;
                continue;
            }
            const u32 h = base_holder(s, b);
            if (h != NOBODY && h != me && !friends(s, h, me) && s->bases[b].pieces >= least) *near = h;
        }
    return n;
}

/* Part of the building cost, rounded: to that player's bag, or onto the ground. A single part comes back at half the cost. */
static void refund(sim *s, const piece_def *d, float share, vec3 pos, u32 to) {
    for (int i = 0; i < d->cost_count; i++) {
        int n = (int)((float)d->cost[i].count * share + 0.5f);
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
    unsettle(s, group_of(s, i));
    piece_erase(s, i);
    if (salvage && !s->players[salvage_to].cheats.build_free) {
        /* A little weather is no damage. What was only just put there comes back whole, and nobody learned anything by it */
        const float left = clampf(p.hp / maxf(d->hp, 1), 0, 1);
        const int whole = left > 0.9f, misplaced = whole && p.placed && (u32)s->tick + 1 - p.placed < TAKE_BACK;
        refund(s, d, misplaced ? 1 : whole ? 0.5f : 0.5f * left, p.pos, salvage_to);
        if (misplaced) skill_gain(s, salvage_to, SKILL_BUILDING, -0.25f);
    }
    sim_emit_by(s, salvage ? salvage_to : NOBODY, salvage ? EV_PIECE_REMOVED : EV_PIECE_COLLAPSED, p.pos, i, p.def, 0);
}

static void piece_hurt(sim *s, u32 i, float hurt) {
    if (s->c->pieces[s->pieces[i].def].device == DEVICE_CLIMATE_CORE) return;       /* the goal of the game can't be lost */
    s->pieces[i].hp -= hurt;
    if (s->pieces[i].hp <= 0) piece_destroy(s, i, NOBODY);
}

void piece_wear(sim *s, u32 i, float share) { if (alive(s, i) && share > 0) piece_hurt(s, i, share * s->c->pieces[s->pieces[i].def].hp); }

void piece_damage(sim *s, u32 i, float hurt, damage_type type, u32 by) {
    if (!alive(s, i) || !(hurt > 0) || !may_break(s, by, i)) return;
    const float loss = hurt * (1 - clampf(s->c->pieces[s->pieces[i].def].resist[type], 0, 1));
    if (loss > 0 && by < MAX_PLAYERS && s->pieces[i].owner < MAX_PEOPLE && s->pieces[i].owner != person_of(s, by)) fight_mark(s, by, NOBODY);   /* razing is fighting */
    const u32 base = s->rules.online ? s->pieces[i].base : 0;
    if (loss > 0) piece_hurt(s, i, loss);
    if (by == NOBODY && !s->pieces[i].used) raid_took(s, base);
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

/* Takes `share` of the cost from the bag and then from the chests around, all or nothing. */
static int pay(sim *s, u32 who, const piece_def *d, float share) {
    if (s->players[who].cheats.build_free) return 1;
    stock_list k;
    char lacks[64];
    stock_open(s, who, &k);
    if (stock_lacks(s, who, &k, d->cost, d->cost_count, share, lacks, sizeof lacks)) return refuse(s, who, lacks);
    stock_pay(s, who, &k, d->cost, d->cost_count, share);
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
    char named[64];
    u32 owner = person_of(s, who);
    if (!why && cmd->trusted) why = console_problem(s, who, p.pos, &owner);     /* on a stranger's ground it is a gift to them */
    else if (!why) why = claim_named(s, who, p.pos, claim_problem(s, who, p.pos, (int)cmd->a), named, sizeof named);
    if (!why && build_reach(s, who, (int)cmd->a, p.pos) > BUILD_REACH) why = "Too far away";
    int i = s->piece_free;
    while (i < s->piece_top && s->pieces[i].used) i++;
    s->piece_free = i;
    if (!why && i >= MAX_PIECES) why = "Too many pieces";
    if (why) { refuse(s, who, why); return; }
    piece *q = &s->pieces[i];
    const int top = s->piece_top;
    memset(q, 0, sizeof *q);
    q->def = (u16)cmd->a; q->used = 1; q->on = 1; q->device = NONE16; q->owner = d->device == DEVICE_CLIMATE_CORE ? NOBODY : (u16)owner; q->base = NONE16;     /* a core, built with a cheat, is nobody's: so says the save too */
    q->lock = d->device == DEVICE_BED ? LOCK_PRIVATE : LOCK_CREW;
    q->pos = cmd->pos; q->yaw = remainderf(cmd->yaw, 2 * PI_F);
    q->hp = d->hp; q->stability = stability; q->body = PHYS_NONE; q->placed = (u32)s->tick + 1;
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
    if (q->owner < MAX_PEOPLE) { s->people[q->owner].pieces++; s->people[q->owner].devices += dev >= 0; }
    body_sync(s, i);
    nodes_cover(s, (u32)i);
    base_join(s, i);
    unsettle(s, group_of(s, (u32)i));
    rooms_changed(s, q->base);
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
    p->placed = 0;
    if (p->body != PHYS_NONE) phys_remove(s->phys, p->body);
    p->body = PHYS_NONE;
    body_sync(s, i);
    unsettle(s, group_of(s, i));
    rooms_changed(s, p->base);
    s->network_dirty = 1;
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

/* A door does not shut on its owner's people, nor on a creature. A stranger in the doorway does not hold it open:
 * `owner` is the person whose door it is, NOBODY for a door that waits for everybody. */
static int anyone_at(const sim *s, const part *leaf, const box *b, int n, u32 owner) {
    for (u32 k = 0; k < (u32)s->player_top; k++)
        if (player_active(s, k) && (owner >= MAX_PEOPLE || friends(s, person_of(s, k), owner)) && hits_capsule(leaf, b, n, s->players[k].body.pos, 0.28f, 1.75f)) return 1;
    for (int k = 0; k < s->creature_top; k++) {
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
        const u32 owner = s->rules.online ? p->owner : NOBODY;
        if (anyone_at(s, &leaf, b, n, owner)) { refuse(s, who, "The door is blocked"); return; }
        p->open = 0;
        /* Whoever stood in it to keep it open is put on the side they were on */
        for (u32 k = 0; k < (u32)s->player_top && owner < MAX_PEOPLE; k++) {
            capsule_state *o = &s->players[k].body;
            if (!player_active(s, k) || !hits_capsule(&leaf, b, n, o->pos, 0.28f, 1.75f)) continue;
            const vec3 l = to_local(&frame, o->pos);
            for (int side = 0; side < 2; side++) {
                const vec3 out = to_world(&frame, v3(l.x, l.y, ((l.z >= 0) != side ? 1.0f : -1.0f)));
                u32 body[1];
                if (phys_sphere(s->phys, v3_add(out, v3(0, 1, 0)), 0.4f, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP), body, 1)) continue;
                o->pos = out; o->vel = v3(0, 0, 0);
                break;
            }
        }
    } else p->open = to_local(&frame, s->players[who].body.pos).z > 0 ? 1 : 2; /* swings away from whoever opens it */
    body_sync(s, i);
    rooms_changed(s, p->base);
    noise_at(s, p->pos, 6);
    sim_emit_by(s, who, EV_DOOR, p->pos, i, p->def, p->open != 0);
}

static void drink(sim *s, u32 who, u32 i, device *v) {
    survival *l = &s->players[who].life;
    if (v->water_stored < 0.05f) { sim_message(s, who, "%s: no water in it", s->c->pieces[s->pieces[i].def].name); return; }
    if (l->water >= 99) { refuse(s, who, "You are not thirsty"); return; }
    const float litres = minf(minf(v->water_stored, 0.5f), (100 - l->water) / 80);        /* like a bottle: 0.5 l are 40 points */
    v->water_stored -= litres;
    l->water = minf(100, l->water + litres * 80);
    if (device_water_dirty(s, s->pieces[i].device)) {
        l->toxicity = minf(100, l->toxicity + litres * 16);
        l->infection = minf(100, l->infection + litres * 16);
    }
    sim_emit_by(s, who, EV_DRINK, s->pieces[i].pos, NONE32, NONE16, litres);
    player_do(s, who, DOING_DRINK, 0, doing_seconds[DOING_DRINK]);
}

/* Locked: said to the player and written down as a refusal. Trying a handle is no offence */
static int locked(sim *s, u32 who, const char *why) {
    sim_refuse(s, who, CMD_USE_PIECE, REFUSE_LOCKED);
    return refuse(s, who, why);
}

static void cmd_use(sim *s, u32 who, u32 i, int trusted) {
    if (!in_reach(s, who, i)) return;
    player *me = &s->players[who];
    const piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    if (d->shape == SHAPE_DOORWAY) {                  /* the frame is easier to hit than the open leaf */
        u32 list[64];
        const int n = nearby_pieces(s, p->pos, 1, list, COUNT(list));
        for (int k = 0; k < n; k++) if (s->c->pieces[s->pieces[list[k]].def].shape == SHAPE_DOOR && v3_dist(s->pieces[list[k]].pos, p->pos) < TOL) { cmd_use(s, who, list[k], trusted); return; }
        return;
    }
    const u32 mine = person_of(s, who);
    if (!trusted && !(p->device == NONE16 ? sim_may(s, who, i, RIGHT_USE) : sim_may_open(s, who, p->device))) { locked(s, who, "Locked"); return; }
    if (d->shape == SHAPE_DOOR) { use_door(s, who, i); return; }
    if (p->device == NONE16) return;
    device *v = &s->devices[p->device];
    const sim_cmd toggle = { .kind = CMD_TOGGLE_DEVICE, .a = p->device };
    if (v->container == NONE16) switch (v->kind) {
    case DEVICE_SWITCH: case DEVICE_LIGHT: case DEVICE_HEATER: case DEVICE_COOLER: case DEVICE_AIR_FILTER: case DEVICE_ALARM: case DEVICE_SHIELD: network_command(s, who, &toggle); return;
    case DEVICE_TANK: case DEVICE_RAIN_COLLECTOR: case DEVICE_PURIFIER: drink(s, who, i, v); return;
    case DEVICE_BED: {
        /* A bed is one player's: it is where they come back to life. Its owner gets it back from whoever was let into it */
        const u32 sleeper = v->user ? v->user - 1u : NOBODY;
        if (sleeper != mine && sleeper < MAX_PEOPLE && s->people[sleeper].used) {
            if (p->owner != mine) { refuse(s, who, "Somebody else sleeps here"); return; }
            person_bed(s, sleeper, NONE32);
        }
        for (u32 k = 0; k < (u32)s->player_top; k++)
            if (k != who && s->players[k].used && s->players[k].bed_piece == i) { refuse(s, who, "Somebody else sleeps here"); return; }
        if (me->bed_piece != i) sim_message(s, who, "You will wake up here");
        person_bed(s, mine, i);
        me->spawn = v3_add(p->pos, v3(0, 0.6f, 0));
        return;
    }
    case DEVICE_CLIMATE_CORE: return;                 /* player.c repairs it */
    default: break;
    }
    me->open_device = p->device;
    me->open_container = v->container == NONE16 ? NONE32 : v->container;
}

/* What others rest on goes at the second click only, and the first one says so */
static int torn(sim *s, u32 who, u32 i) {
    player *const p = &s->players[who];
    const int rests = build_rests(s, i);
    if (!rests || (p->tear == i && s->tick < p->tear_until && rests <= p->tear_rests)) { p->tear_until = 0; return 1; }
    p->tear = i; p->tear_rests = (u16)rests; p->tear_until = s->tick + TEAR_SECONDS * SIM_HZ;
    sim_message(s, who, rests == 1 ? "1 piece rests on this. Click again to remove both" : "%d pieces rest on this. Click again to remove them all", rests);
    return 0;
}

void build_command(sim *s, u32 who, const sim_cmd *cmd) {
    switch (cmd->kind) {
    case CMD_BUILD: cmd_build(s, who, cmd); break;
    case CMD_UPGRADE_PIECE:
        if (!cmd->trusted && alive(s, cmd->a) && !sim_may(s, who, cmd->a, RIGHT_CHANGE)) refuse(s, who, "This is not yours");
        else cmd_upgrade(s, who, cmd->a);
        break;
    case CMD_REPAIR_PIECE: cmd_repair(s, who, cmd->a); break;         /* a gift, whoever's wall it is */
    case CMD_REMOVE_PIECE:
        if (!in_reach(s, who, cmd->a)) break;
        if (s->c->pieces[s->pieces[cmd->a].def].device == DEVICE_CLIMATE_CORE) refuse(s, who, "This has to stay");
        else if (!cmd->trusted && !sim_may(s, who, cmd->a, RIGHT_CHANGE)) refuse(s, who, "This is not yours");
        else if (cmd->trusted || torn(s, who, cmd->a)) piece_destroy(s, cmd->a, who);
        break;
    case CMD_USE_PIECE: cmd_use(s, who, cmd->a, cmd->trusted); break;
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

/* Loose pieces of one group fall, a few each tick: a tower takes about half a second, a town a few. */
static int fall_some(sim *s, build_work *w, u32 g, int allowed) {
    int budget = mini(clampi((int)w->left[g] / 8, 6, FALL_MOST), allowed), fell = 0;
    u32 i = w->from[g];
    for (; i < (u32)s->piece_top && budget > 0; i++) {
        const piece p = s->pieces[i];
        if (!p.used || p.stability > MIN_STABILITY || !member(s, w, g, i)) continue;
        const piece_def *d = &s->c->pieces[p.def];
        piece_erase(s, i);
        refund(s, d, 0.3f, p.pos, NOBODY);
        sim_emit(s, EV_PIECE_COLLAPSED, p.pos, i, p.def, 1);
        budget--; fell++;
        if (w->left[g]) w->left[g]--;
    }
    w->from[g] = i;
    if (i >= (u32)s->piece_top) w->left[g] = 0;  /* there is no more to find */
    if (!w->left[g]) { w->state[g] = CLEAN; w->busy--; }
    return fell;
}

/* Everything is to be looked at: after loading, or when a game goes online and its groups become others. */
static void unsettle_all(sim *s, build_work *w) {
    int missing = 0;
    for (int i = 0; i < s->piece_top; i++)        /* after loading bodies are missing */
        if (s->pieces[i].used && s->pieces[i].body == PHYS_NONE) { body_sync(s, i); missing++; }
    if (missing) nodes_cover_all(s);
    memset(w->state, CLEAN, sizeof w->state);
    w->solving = -1;
    w->whole = whole(s);
    w->busy = w->turn = 0;
    w->high = s->base_top;
    if (w->whole) { w->state[0] = UNSOLVED; w->busy = 1; return; }
    for (int b = 0; b < s->base_top; b++) if (s->bases[b].used) { w->state[b] = UNSOLVED; w->busy++; }
    w->state[CORE_GROUP] = UNSOLVED; w->busy++;
}

void build_tick(sim *s) {
    if (!s->cheats.no_weather) weather_wear(s);
    if (!s->structure_dirty) return;
    build_work *w = work(s);
    if (s->structure_dirty == DIRTY || w->whole != whole(s)) unsettle_all(s, w);
    s->structure_dirty = WORK;
    const int top = w->whole ? 1 : maxi(maxi(s->base_top, w->high), 1);   /* then the world's own group, which is the last */
    #define GROUP(k) ((k) < top ? (u32)(k) : (u32)CORE_GROUP)
    /* What is loose falls: a group that changed in this tick is solved first */
    for (int k = 0, allowed = FALL_TICK; k <= top && allowed > 0 && w->busy; k++) {
        const u32 g = GROUP((w->turn + k) % (top + 1));
        if (w->state[g] == FALLING) allowed -= fall_some(s, w, g, allowed);
    }
    int budget = SOLVE_BUDGET;
    while (budget > 0 && w->busy) {
        if (w->solving < 0) {
            int k = 0;
            while (k <= top && w->state[GROUP((w->turn + k) % (top + 1))] != UNSOLVED) k++;
            if (k > top) break;                  /* the rest is falling */
            const u32 g = GROUP((w->turn + k) % (top + 1));
            w->turn = (w->turn + k + 1) % (top + 1);
            budget -= solve_begin(s, w, g);
        }
        if (!solve_some(s, w, &budget)) break;
        solve_end(s, w);
    }
    #undef GROUP
    if (!w->busy) s->structure_dirty = w->high = 0;
}
