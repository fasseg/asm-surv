/* Rooms: closed groups of 3 x 3 x 3 m cells between walls, floors and roofs, with their own air.
 *
 * Every group of pieces that shares a building grid gets a cell map in its own frame. A face between two cells is open,
 * leaky (a bare doorway, an open door, a wall that isn't airtight) or sealed. Whatever the outside can't reach through open
 * faces is a room, and it is airtight when no leaky face leads out, also not by way of other rooms.
 * A roof closes the cell it stands in at the top, at its low edge and at its gables; the high edge needs a wall or another roof. */
#include "sim/sim.h"
#include <stdlib.h>

enum { OPEN, LEAKY, SEALED };
enum { MAX_CELLS = 1 << 18, HASH_SIZE = 1 << 16, PERIOD = 30, REMAP_BUDGET = 3000 };   /* cells of one cluster; pieces mapped anew in a tick */
/* A base beyond this many pieces is mapped over several ticks, so many pieces looked at in each */
enum { SLICED_FROM = 16000, SLICE = 12000 };
static_assert((int)HASH_SIZE >= (int)MAX_PIECES, "a list per place: with fewer, far pieces share lists and the search looks at them again and again");
enum { GROUPS = MAX_BASES };
#define CELL 3.0f
#define TOL 0.25f

/* x, level, z. map: room slot + 1 of each cell, or 0. fresh: made by a mapping that is not through yet, nobody looks into it */
typedef struct cluster { vec3 pos; float yaw, s, c; int lo[3], dim[3], next, fresh; u16 *map; } cluster;
typedef struct found { vec3 at, min, max; u16 cells; u8 leaky; } found;

/* Rooms are made for one group of pieces at a time, the groups that build.c solves stability for: alone in the world
 * everything there is, on a server each base. So a wall put up in one base costs what that base costs. */
typedef struct rooms_work {
    cluster *clusters; int count, cap, spare;                    /* slots; spare: the first unused one, linked by next */
    int first[GROUPS];                                           /* the clusters of each group, in the order they were found */
    u16 owner[MAX_ROOMS];                                        /* group + 1 of each room slot, 0: a room from the save that nobody claimed yet */
    u8 dirty[GROUPS];
    int dirty_count, dirty_top, whole;                           /* dirty_top: one past the highest group marked */
    room *old; int old_count;                                    /* the saved rooms, until every group has made its own: their air is taken over */
    /* A big group being mapped over several ticks, from a copy of the pieces as they were when it began. job: its number
     * in the shared scratch space below, 0 none. Whoever else maps in between takes that space, and the job begins again. */
    u64 job; u32 job_group; int job_tries, big_next;             /* big_next: group + 1 of a big one that waits for a tick of its own */
    piece *copy; int copy_cap;
} rooms_work;

/* Only used while one group is mapped. */
static struct {
    const piece *pieces; int top;                                /* the pieces that are mapped: the game's, or a job's copy */
    u64 job;                                                     /* whose it is across ticks, 0: nobody's */
    int seed, phase, n, i;                                       /* where the mapping is: the piece to start from next; 0 looking for one,
                                                                    1 listing its cluster (n found, i looked around from), 2 the rooms of it */
    cluster k;
    int head[HASH_SIZE], list[MAX_PIECES];
    /* What the search asks of a piece, side by side: one piece is one place in memory.
     * at: half cells on x and z, whole levels. frame: the cluster whose grid at and fits were worked out for */
    struct spot { int next; u32 frame; i16 at[3]; u8 seen, fits; } p[MAX_PIECES];
    u32 serial;
    u8 floor[MAX_CELLS], west[MAX_CELLS], north[MAX_CELLS], roof[MAX_CELLS]; /* faces at -y, -x, -z. roof: state * 4 + direction of the high edge */
    int stack[MAX_CELLS];
    u16 up[MAX_ROOMS + 1];
    u16 *map;                                                    /* of the cluster being mapped: room found + 1, OUTSIDE, or 0 */
    found rooms[MAX_ROOMS]; int room_count, room_limit;          /* found in this group so far; how many slots there are for them */
    cluster *made[MAX_ROOMS]; int made_count;                    /* its clusters with rooms */
} M;

static vec3 to_local(const cluster *k, vec3 p) {
    const vec3 d = v3_sub(p, k->pos);
    return v3(k->c * d.x - k->s * d.z, d.y, k->s * d.x + k->c * d.z);
}
static vec3 to_world(const cluster *k, vec3 v) { return v3_add(k->pos, v3(k->c * v.x + k->s * v.z, v.y, -k->s * v.x + k->c * v.z)); }
/* By column and height: the three heights one asks for lie side by side in the table. A tall house is no long list. */
static u32 hash_at(int x, int y, int z) { return (hash_u32((u32)x * 73856093u ^ (u32)z * 19349663u) + (u32)y) % HASH_SIZE; }
static int grid(float v) { return (int)floorf(v / 4.5f); }

static int encloses(const piece_def *d) {
    return d->shape == SHAPE_FOUNDATION || d->shape == SHAPE_FLOOR || d->shape == SHAPE_WALL || d->shape == SHAPE_DOORWAY || d->shape == SHAPE_WINDOW ||
           d->shape == SHAPE_DOOR || d->shape == SHAPE_ROOF;
}

/* Lattice position of a piece in the cluster's frame, 0 when it is not on its grid. */
static int on_lattice(const cluster *k, const piece *p, int at[3]) {
    const float turn = (p->yaw - k->yaw) / (PI_F * 0.5f);
    if (fabsf(turn - roundf(turn)) > 0.03f) return 0;
    const vec3 l = to_local(k, p->pos);
    const float x = l.x / 1.5f, y = l.y / CELL, z = l.z / 1.5f;
    at[0] = (int)roundf(x); at[1] = (int)roundf(y); at[2] = (int)roundf(z);
    return fabsf(x - (float)at[0]) < TOL && fabsf(y - (float)at[1]) < TOL * 0.5f && fabsf(z - (float)at[2]) < TOL;
}

/* Lists all pieces joined to the seed, by distance on the common grid: begun here, and gone on with below. */
static void collect_begin(int seed) {
    const piece *p0 = &M.pieces[seed];
    M.k = (cluster){ .pos = p0->pos, .yaw = p0->yaw, .s = sinf(p0->yaw), .c = cosf(p0->yaw) };
    M.n = M.i = 0;
    M.list[M.n++] = seed;
    M.p[seed].seen = 1;
    M.serial++;
    memset(M.p[seed].at, 0, sizeof M.p[seed].at);
}
/* 1 when the list is complete; 0 when the budget, counted in pieces looked around from, ran out first */
static int collect_some(int *budget) {
    const cluster *const k = &M.k;
    int n = M.n;
    for (; M.i < n; M.i++) {
        if (*budget <= 0) { M.n = n; return 0; }
        --*budget;
        const int a = M.list[M.i];
        const int gx = grid(M.pieces[a].pos.x), gy = grid(M.pieces[a].pos.y), gz = grid(M.pieces[a].pos.z);
        const int mine[3] = { M.p[a].at[0], M.p[a].at[1], M.p[a].at[2] };
        for (int z = gz - 1; z <= gz + 1; z++) for (int x = gx - 1; x <= gx + 1; x++) for (int y = gy - 1; y <= gy + 1; y++)
            for (int *at = &M.head[hash_at(x, y, z)], b; (b = *at) >= 0;) {
                struct spot *const q = &M.p[b];
                if (q->seen) { *at = q->next; continue; }        /* found already: out of the list, nobody looks for it again */
                at = &q->next;
                /* The same piece comes up from several sides: where it lies on this grid is worked out once */
                if (q->frame != M.serial) {
                    int on[3];
                    q->frame = M.serial;
                    q->fits = (u8)on_lattice(k, &M.pieces[b], on);
                    for (int c = 0; c < 3; c++) q->at[c] = (i16)clampi(on[c], -32768, 32767);
                }
                if (!q->fits) continue;
                const int dx = abs(q->at[0] - mine[0]), dy = abs(q->at[1] - mine[1]), dz = abs(q->at[2] - mine[2]);
                if (dx > 2 || dy > 1 || dz > 2) continue;
                q->seen = 1;
                M.list[n++] = b;
            }
    }
    M.n = n;
    return 1;
}

static void raise(u8 *face, int state) { if (*face < state) *face = (u8)state; }

static void mark(const sim *s, const cluster *k, int i, int sx, int sxy) {
    const piece *p = &M.pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    const int hx = M.p[i].at[0], hz = M.p[i].at[2], odd_x = hx & 1, odd_z = hz & 1;
    const int cell = ((hx + odd_x) / 2 - k->lo[0]) + ((hz + odd_z) / 2 - k->lo[2]) * sx + (M.p[i].at[1] - k->lo[1]) * sxy;
    const int state = d->airtight ? SEALED : LEAKY;
    switch (d->shape) {
    case SHAPE_FOUNDATION: if (!odd_x && !odd_z) raise(&M.floor[cell], SEALED); return;
    case SHAPE_FLOOR: if (!odd_x && !odd_z) raise(&M.floor[cell], state); return;
    case SHAPE_ROOF: {
        const int quarter = (int)roundf((p->yaw - k->yaw) / (PI_F * 0.5f)) & 3;
        if (!odd_x && !odd_z) M.roof[cell] = (u8)(state * 4 + quarter);
        return;
    }
    default: break;
    }
    if (odd_x == odd_z) return;
    raise(odd_x ? &M.west[cell] : &M.north[cell], d->shape == SHAPE_DOORWAY || p->open ? LEAKY : state);
}

/* Directions: 0 -z, 1 -x, 2 +z, 3 +x (as the roof's quarter turns), 4 down, 5 up. */
static int roof_face(int cell, int other, int dir) {
    const int roof = M.roof[cell];
    if (!roof || (roof & 3) == dir) return OPEN;
    if (((roof ^ dir) & 1) && M.roof[other]) return OPEN;        /* the next roof of the same row */
    return roof >> 2;
}
static int face(int cell, int other, int dir) {
    if (dir == 4) return maxi(M.floor[cell], M.roof[other] >> 2);
    if (dir == 5) return maxi(M.floor[other], M.roof[cell] >> 2);
    const int wall = dir == 0 ? M.north[cell] : dir == 1 ? M.west[cell] : dir == 2 ? M.north[other] : M.west[other];
    return maxi(wall, maxi(roof_face(cell, other, dir), roof_face(other, cell, dir ^ 2)));
}

/* Marks all cells reachable through open faces. */
static int flood(const cluster *k, int start, u16 value) {
    const int step[6] = { -k->dim[0], -1, k->dim[0], 1, -k->dim[0] * k->dim[2], k->dim[0] * k->dim[2] };
    int n = 0, cells = 0;
    M.stack[n++] = start;
    M.map[start] = value;
    while (n) {
        const int cell = M.stack[--n], at = cell;
        const int x = at % k->dim[0], z = at / k->dim[0] % k->dim[2], y = at / (k->dim[0] * k->dim[2]);
        const int ok[6] = { z > 0, x > 0, z < k->dim[2] - 1, x < k->dim[0] - 1, y > 0, y < k->dim[1] - 1 };
        cells++;
        for (int d = 0; d < 6; d++) {
            const int other = cell + step[d];
            if (!ok[d] || M.map[other] || face(cell, other, d) != OPEN) continue;
            M.map[other] = value;
            M.stack[n++] = other;
        }
    }
    return cells;
}

static u16 root(u16 i) { while (M.up[i] != i) i = M.up[i] = M.up[M.up[i]]; return i; }

enum { OUTSIDE = 0xffff };
static vec3 cell_center(const cluster *k, int x, int y, int z) {
    return to_world(k, v3((float)(x + k->lo[0]) * CELL, ((float)(y + k->lo[1]) + 0.5f) * CELL, (float)(z + k->lo[2]) * CELL));
}

/* Finds the rooms of one cluster. Its map holds the number of the found room + 1 until map_group gives them slots. */
static void map_cluster(const sim *s, rooms_work *w, cluster *k, int n) {
    int lo[3] = { 1 << 20, 1 << 20, 1 << 20 }, hi[3] = { -(1 << 20), -(1 << 20), -(1 << 20) };
    for (int i = 0; i < n; i++) for (int a = 0; a < 3; a++) {
        const int v = M.p[M.list[i]].at[a];
        lo[a] = mini(lo[a], a == 1 ? v : v >> 1);
        hi[a] = maxi(hi[a], a == 1 ? v : (v + 1) >> 1);
    }
    i64 cells = 1;
    for (int a = 0; a < 3; a++) { k->lo[a] = lo[a] - 1; k->dim[a] = hi[a] - lo[a] + 3; cells *= k->dim[a]; }
    if (cells > MAX_CELLS || M.made_count >= MAX_ROOMS) return;                            /* absurdly spread out: no rooms there */
    const size_t size = (size_t)cells;
    memset(M.floor, 0, size); memset(M.west, 0, size); memset(M.north, 0, size); memset(M.roof, 0, size);
    M.map = calloc(size, sizeof *M.map);
    if (!M.map) die("out of memory");
    for (int i = 0; i < n; i++) mark(s, k, M.list[i], k->dim[0], k->dim[0] * k->dim[2]);
    flood(k, 0, OUTSIDE);
    const int before = M.room_count, sx = k->dim[0], sxz = k->dim[0] * k->dim[2];
    for (int c = 0; c < (int)cells; c++) {
        if (M.map[c]) continue;
        if (M.room_count >= M.room_limit) { flood(k, c, OUTSIDE); continue; }
        found *r = &M.rooms[M.room_count++];
        const int size_of = flood(k, c, (u16)M.room_count);
        *r = (found){ .at = cell_center(k, c % sx, c / sxz, c / sx % k->dim[2]), .min = v3(1e9f, 1e9f, 1e9f), .max = v3(-1e9f, -1e9f, -1e9f), .cells = (u16)mini(size_of, 0xffff) };
    }
    if (M.room_count == before) { free(M.map); return; }
    for (int i = before; i <= M.room_count; i++) M.up[i] = (u16)i;
    const int step[3] = { sx, 1, sxz }, dir[3] = { 2, 3, 5 };
    /* A leak spreads through leaky faces between rooms, so those rooms are judged together. */
    for (int pass = 0; pass < 2; pass++) for (int c = 0; c < (int)cells; c++) {
        const int a = M.map[c];
        for (int f = 0; f < 3; f++) {
            if (c + step[f] >= (int)cells) continue;
            const int b = M.map[c + step[f]];
            if (a == b || (a == OUTSIDE && b == OUTSIDE) || face(c, c + step[f], dir[f]) != LEAKY) continue;
            if (!pass && a != OUTSIDE && b != OUTSIDE) M.up[root((u16)(a - 1))] = root((u16)(b - 1));
            if (pass && (a == OUTSIDE || b == OUTSIDE)) M.rooms[root((u16)((a == OUTSIDE ? b : a) - 1))].leaky = 1;
        }
    }
    for (int i = before; i < M.room_count; i++) M.rooms[i].leaky |= M.rooms[root((u16)i)].leaky;
    for (int c = 0; c < (int)cells; c++) {
        const int m = M.map[c];
        if (m == OUTSIDE) { M.map[c] = 0; continue; }
        found *r = &M.rooms[m - 1];
        const vec3 at = cell_center(k, c % sx, c / sxz, c / sx % k->dim[2]);
        const float e = 1.5f * (fabsf(k->s) + fabsf(k->c));
        r->min = v3(minf(r->min.x, at.x - e), minf(r->min.y, at.y - 1.5f), minf(r->min.z, at.z - e));
        r->max = v3(maxf(r->max.x, at.x + e), maxf(r->max.y, at.y + 1.5f), maxf(r->max.z, at.z + e));
    }
    /* Kept: a slot in the work, at the end of its group's list (map_group links it) */
    if (w->spare < 0) {
        const int cap = w->cap ? w->cap * 2 : 64;
        w->clusters = realloc(w->clusters, (size_t)cap * sizeof *w->clusters);
        if (!w->clusters) die("out of memory");
        for (int i = w->cap; i < cap; i++) { w->clusters[i].map = 0; w->clusters[i].next = i + 1 < cap ? i + 1 : -1; }
        w->spare = w->cap;
        w->cap = cap;
    }
    const int slot = w->spare;
    w->spare = w->clusters[slot].next;
    k->map = M.map;
    k->next = -1;
    k->fresh = 1;
    w->clusters[slot] = *k;
    M.made[M.made_count++] = (cluster *)(size_t)slot;            /* by number: the array may move */
}

static int whole(const sim *s) { return !s->rules.online; }

static void job_drop(rooms_work *w);
static rooms_work *work(sim *s) {
    if (s->rooms_work) return s->rooms_work;
    rooms_work *w = s->rooms_work = calloc(1, sizeof *w);
    if (!w) die("out of memory");
    memset(w->first, 0xff, sizeof w->first);
    w->spare = -1;
    w->whole = whole(s);
    return w;
}
static void drop_clusters(rooms_work *w, u32 g) {
    for (int i = w->first[g], next; i >= 0; i = next) {
        next = w->clusters[i].next;
        free(w->clusters[i].map);
        w->clusters[i].map = 0;
        w->clusters[i].next = w->spare;
        w->spare = i;
    }
    w->first[g] = -1;
}
void rooms_forget(sim *s) {
    rooms_work *w = s->rooms_work;
    if (!w) return;
    if (w->job && M.job == w->job) M.job = 0;
    for (int i = 0; i < w->cap; i++) free(w->clusters[i].map);
    free(w->clusters); free(w->old); free(w->copy); free(w);
    s->rooms_work = 0;
}

void rooms_changed(sim *s, u32 base) {
    rooms_work *w = s->rooms_work;
    if (s->rooms_dirty == 1) return;                             /* everything is made again anyway */
    if (!w || w->whole != whole(s) || base == NONE32) { s->rooms_dirty = 1; return; }
    const u32 g = w->whole ? 0 : base;
    if (g >= GROUPS) return;                                     /* the world's own piece encloses nothing */
    w->dirty_count += !w->dirty[g];
    w->dirty[g] = 1;
    w->dirty_top = maxi(w->dirty_top, (int)g + 1);
    s->rooms_dirty = 2;
}

void rooms_joined(sim *s, u32 to, u32 from) {
    rooms_work *w = s->rooms_work;
    rooms_changed(s, to); rooms_changed(s, from);
    if (!w || s->rooms_dirty == 1 || to >= GROUPS || from >= GROUPS) return;
    if (w->job && (w->job_group == to || w->job_group == from)) job_drop(w);          /* its group is another one now; both are mapped again */
    for (int i = 0; i < s->room_count; i++) if (w->owner[i] == from + 1) w->owner[i] = (u16)(to + 1);     /* their air stays */
}

const room *room_at(const sim *s, vec3 pos) {
    const rooms_work *w = s->rooms_work;
    if (!w || !s->room_count) return 0;
    const u32 g = w->whole ? 0 : base_at(s, pos);
    if (g >= GROUPS) return 0;
    for (int i = w->first[g]; i >= 0; i = w->clusters[i].next) {
        const cluster *k = &w->clusters[i];
        const vec3 l = to_local(k, pos);
        const int x = (int)floorf(l.x / CELL + 0.5f) - k->lo[0], y = (int)floorf((l.y + 0.05f) / CELL) - k->lo[1], z = (int)floorf(l.z / CELL + 0.5f) - k->lo[2];
        if (x < 0 || y < 0 || z < 0 || x >= k->dim[0] || y >= k->dim[1] || z >= k->dim[2]) continue;
        const int m = k->map[x + (z + y * k->dim[2]) * k->dim[0]];
        if (m && m <= s->room_count && s->rooms[m - 1].used) return &s->rooms[m - 1];
    }
    return 0;
}

int roof_above(const sim *s, vec3 pos, u32 ignore) {
    ray_hit hit;
    for (int i = 0; i < 4; i++) {
        if (!phys_raycast(s->phys, pos, v3(0, 1, 0), 40, BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_PROP), ignore, &hit)) return 0;
        if (hit.kind == BODY_PROP) return 1;
        const int shape = hit.owner < (u32)s->piece_top && s->pieces[hit.owner].used ? s->c->pieces[s->pieces[hit.owner].def].shape : SHAPE_PROP;
        if (shape == SHAPE_ROOF || shape == SHAPE_FLOOR || shape == SHAPE_FOUNDATION) return 1;
        ignore = hit.body;                                       /* a wall, stairs or a lamp: look past it */
        pos = v3_add(hit.pos, v3(0, 0.01f, 0));
    }
    return 0;
}
int is_sheltered(const sim *s, vec3 pos) { return roof_above(s, v3_add(pos, v3(0, 0.1f, 0)), PHYS_NONE); }

static float outside_air(const sim *s, vec3 p) { return air_temperature(&s->weather, terrain_biome(s->ground, p.x, p.z), s->time, p.y); }

static void take_air(room *r, const found *f, const room *o, int *best) {
    if (!o->used || o->cells >= *best || f->at.x < o->min.x || f->at.y < o->min.y || f->at.z < o->min.z || f->at.x > o->max.x || f->at.y > o->max.y || f->at.z > o->max.z) return;
    *best = o->cells;
    r->temperature = o->temperature; r->clean = o->clean; r->heated = o->heated;
}

/* The rooms of one group are made again from its pieces in three steps: map_begin, map_some until it says it is through,
 * map_end. Until the last of them the old rooms stand. */
static void map_begin(const sim *s, const rooms_work *w, u32 g, const piece *pieces, int top) {
    int slots = 0;
    for (int i = 0; i < s->room_count; i++) slots += !s->rooms[i].used || w->owner[i] == g + 1;
    M.pieces = pieces; M.top = top;
    M.job = 0;
    M.room_count = M.made_count = 0;
    M.room_limit = slots + MAX_ROOMS - s->room_count;
    M.seed = M.phase = 0;
    memset(M.head, 0xff, sizeof M.head);
    for (int i = top - 1; i >= 0; i--) {
        const piece *p = &pieces[i];
        M.p[i].seen = !p->used || !(w->whole || p->base == g) || !encloses(&s->c->pieces[p->def]);
        if (M.p[i].seen) continue;
        const u32 h = hash_at(grid(p->pos.x), grid(p->pos.y), grid(p->pos.z));
        M.p[i].next = M.head[h];
        M.head[h] = i;
    }
}

/* 1 when every cluster of the group is found and has its rooms */
static int map_some(const sim *s, rooms_work *w, int budget) {
    const int whole_budget = budget;
    for (;;) {
        if (M.phase == 0) {
            for (; M.seed < M.top; M.seed++) {
                const int shape = M.p[M.seed].seen ? SHAPE_PROP : s->c->pieces[M.pieces[M.seed].def].shape;
                if (shape == SHAPE_FOUNDATION || shape == SHAPE_FLOOR) break;              /* a room has a floor */
            }
            if (M.seed >= M.top) return 1;
            collect_begin(M.seed++);
            M.phase = 1;
        }
        if (M.phase == 1) {
            if (!collect_some(&budget)) return 0;
            M.phase = 2;
        }
        /* The rooms of a large cluster cost about a fifth of what listing it did, and get a tick that has that much left */
        if (M.n >= 6) {
            if (budget < M.n / 5 && budget < whole_budget) return 0;
            map_cluster(s, w, &M.k, M.n);
            budget -= M.n / 5;
        }
        M.phase = 0;
    }
}

/* Clusters of a mapping that did not get to its end */
static void drop_fresh(rooms_work *w) {
    for (int i = 0; i < w->cap; i++) {
        cluster *k = &w->clusters[i];
        if (!k->fresh) continue;
        free(k->map);
        k->map = 0; k->fresh = 0;
        k->next = w->spare;
        w->spare = i;
    }
}

/* The old rooms go and the found ones come. New rooms take over the air of the smallest old one at their place. */
static void map_end(sim *s, rooms_work *w, u32 g) {
    static room old[MAX_ROOMS];
    int old_count = 0;
    for (int i = 0; i < s->room_count; i++)
        if (s->rooms[i].used && w->owner[i] == g + 1) { old[old_count++] = s->rooms[i]; s->rooms[i] = (room){ 0 }; w->owner[i] = 0; }
    drop_clusters(w, g);
    /* A slot for every room found, the lowest free ones in the order they were found */
    static u16 slot_of[MAX_ROOMS + 1];
    for (int i = 0, slot = 0; i < M.room_count; i++, slot++) {
        while (slot < MAX_ROOMS && s->rooms[slot].used) slot++;
        slot_of[i + 1] = 0;
        if (slot >= MAX_ROOMS) continue;                         /* others took slots meanwhile: no room there until it is mapped again */
        const found *f = &M.rooms[i];
        room *r = &s->rooms[slot];
        *r = (room){ .used = 1, .airtight = !f->leaky, .cells = f->cells, .min = f->min, .max = f->max, .temperature = outside_air(s, f->at) };
        int best = MAX_CELLS;
        for (int k = 0; k < old_count; k++) take_air(r, f, &old[k], &best);
        for (int k = 0; k < w->old_count; k++) take_air(r, f, &w->old[k], &best);
        w->owner[slot] = (u16)(g + 1);
        slot_of[i + 1] = (u16)(slot + 1);
        s->room_count = maxi(s->room_count, slot + 1);
    }
    while (s->room_count > 0 && !s->rooms[s->room_count - 1].used) s->room_count--;
    for (int i = 0, last = -1; i < M.made_count; i++) {
        const int at = (int)(size_t)M.made[i];
        cluster *k = &w->clusters[at];
        const int cells = k->dim[0] * k->dim[1] * k->dim[2];
        for (int c = 0; c < cells; c++) if (k->map[c]) k->map[c] = slot_of[k->map[c]];
        k->fresh = 0;
        if (last < 0) w->first[g] = at; else w->clusters[last].next = at;
        last = at;
    }
    M.made_count = 0;
    M.job = 0;
    /* Which sides of a piece are indoors: walls 1 = local +z, 2 = local -z; floors and roofs 1 = above, 2 = below. */
    for (int i = 0; i < s->piece_top; i++) {
        piece *p = &s->pieces[i];
        if (!p->used || !(w->whole || p->base == g)) continue;
        const piece_def *d = &s->c->pieces[p->def];
        p->room_sides = 0;
        if (!encloses(d)) continue;
        const int flat = d->shape == SHAPE_FOUNDATION || d->shape == SHAPE_FLOOR || d->shape == SHAPE_ROOF;
        const vec3 up = v3(0, 1, 0), out = yaw_rotate(v3(0, 0, 0.6f), p->yaw);
        const vec3 a = flat ? v3_add(p->pos, up) : v3_add(v3_add(p->pos, up), out), b = flat ? v3_sub(p->pos, up) : v3_sub(v3_add(p->pos, up), out);
        p->room_sides = (u8)((room_at(s, a) != 0) | (room_at(s, b) != 0) << 1);
    }
}

static void map_group(sim *s, rooms_work *w, u32 g) {
    map_begin(s, w, g, s->pieces, s->piece_top);
    map_some(s, w, INT32_MAX);
    map_end(s, w, g);
}

/* --- a big group over several ticks --- */

static u64 jobs;
static void job_drop(rooms_work *w) {
    if (!w->job) return;
    if (M.job == w->job) M.job = 0;
    drop_fresh(w);
    w->job = 0;
}
/* Begins with a copy of the pieces: what is built or broken meanwhile marks the group again, and the next mapping sees it. */
static void job_begin(sim *s, rooms_work *w, u32 g) {
    if (w->copy_cap < s->piece_top) {
        w->copy_cap = mini(s->piece_top + 4096, MAX_PIECES);
        free(w->copy);
        if (!(w->copy = malloc(sizeof(piece) * (size_t)w->copy_cap))) die("out of memory");
    }
    memcpy(w->copy, s->pieces, sizeof(piece) * (size_t)s->piece_top);
    drop_fresh(w);
    map_begin(s, w, g, w->copy, s->piece_top);
    M.job = w->job = ++jobs;
    w->job_group = g;
}
/* A step of the job. 1 when it is through, one way or the other. */
static int job_some(sim *s, rooms_work *w) {
    const u32 g = w->job_group;
    if (M.job != w->job) {                                       /* another game mapped meanwhile */
        job_drop(w);
        if (++w->job_tries > 2) { map_group(s, w, g); w->job_tries = 0; return 1; }       /* it keeps happening: at once then */
        job_begin(s, w, g);
    }
    if (!map_some(s, w, SLICE)) return 0;
    map_end(s, w, g);
    w->job = 0; w->job_tries = 0;
    return 1;
}

/* Everything again: after loading, or when a game goes online. The rooms that were there give their air to the new ones. */
static void all_again(sim *s, rooms_work *w) {
    job_drop(w);
    w->big_next = 0;
    for (u32 g = 0; g < GROUPS; g++) if (w->first[g] >= 0) drop_clusters(w, g);
    free(w->old);
    w->old_count = s->room_count;
    w->old = malloc(sizeof(room) * (size_t)maxi(s->room_count, 1));
    if (!w->old) die("out of memory");
    memcpy(w->old, s->rooms, sizeof(room) * (size_t)s->room_count);
    memset(s->rooms, 0, sizeof s->rooms);
    memset(w->owner, 0, sizeof w->owner);
    memset(w->dirty, 0, sizeof w->dirty);
    s->room_count = 0;
    w->whole = whole(s);
    w->dirty_count = 0;
    for (int g = 0; g < (w->whole ? 1 : s->base_top); g++) if (w->whole || s->bases[g].used) { w->dirty[g] = 1; w->dirty_count++; w->dirty_top = g + 1; }
}

static void rooms_update(sim *s) {
    rooms_work *w = work(s);
    sim_key(s);
    if (s->rooms_dirty == 1 || w->whole != whole(s)) {
        if (whole(s) && !build_settled(s, 0)) return;            /* alone in the world the saved rooms stay until the new ones are made */
        all_again(s, w);
    }
    s->rooms_dirty = 2;
    /* A big base has the tick to itself, and the scratch space until it is through: the others wait those few ticks */
    const int was_job = w->job != 0;
    if (was_job && !job_some(s, w)) return;
    int budget = was_job ? 0 : REMAP_BUDGET, first = 0;
    if (w->big_next && budget > 0) { first = w->big_next - 1; w->big_next = 0; }
    for (int n = 0, g = first; n < w->dirty_top && w->dirty_count && budget > 0; n++, g = (g + 1) % w->dirty_top) {
        if (!w->dirty[g] || !build_settled(s, (u32)g)) continue;                           /* not while its pieces are still falling */
        if (!w->whole && s->bases[g].pieces >= SLICED_FROM) {
            if (budget < REMAP_BUDGET) { w->big_next = g + 1; continue; }                  /* in the next tick, before the others */
            w->dirty[g] = 0;
            w->dirty_count--;
            job_begin(s, w, (u32)g);
            if (!job_some(s, w)) return;
            break;
        }
        map_group(s, w, (u32)g);
        w->dirty[g] = 0;
        w->dirty_count--;
        budget -= w->whole ? budget : (int)s->bases[g].pieces + 200;
    }
    if (w->dirty_count || w->job) return;
    free(w->old);
    w->old = 0; w->old_count = w->dirty_top = 0;
    s->rooms_dirty = 0;
}

void rooms_tick(sim *s) {
    if (s->rooms_dirty) rooms_update(s);
    if (s->tick % PERIOD || !s->room_count) return;
    static float heat[MAX_ROOMS], filters[MAX_ROOMS];
    const float dt = PERIOD * SIM_DT * sim_rate(s);
    memset(heat, 0, sizeof heat); memset(filters, 0, sizeof filters);
    for (int i = 0; i < s->device_top; i++) {
        const device *d = &s->devices[i];
        if (!d->used || !d->active) continue;
        const piece_def *p = &s->c->pieces[s->pieces[d->piece].def];
        if (p->heat == 0 && d->kind != DEVICE_AIR_FILTER) continue;
        const room *r = room_at(s, v3_add(s->pieces[d->piece].pos, v3(0, 0.1f, 0)));
        if (!r) continue;
        const float share = p->power < 0 ? d->satisfied : 1;
        heat[r - s->rooms] += p->heat * share;
        if (d->kind == DEVICE_AIR_FILTER) filters[r - s->rooms] += share;
    }
    for (int i = 0; i < s->room_count; i++) {
        room *r = &s->rooms[i];
        if (!r->used) continue;
        const float loss = r->airtight ? 1 / 180.0f : 1 / 45.0f;                          /* share of the difference per second */
        const float air = outside_air(s, v3_lerp(r->min, r->max, 0.5f));
        /* 100 W hold an airtight room of four cells one degree above the outside. */
        const float target = air + heat[i] * 0.04f / (float)maxi(r->cells, 1) * (r->airtight ? 1 : 0.25f);
        r->temperature += (clampf(target, -60, 90) - r->temperature) * (1 - expf(-dt * loss));
        r->heated = heat[i] != 0;
        const float fresh = filters[i] * 12 / (float)maxi(r->cells, 1);                    /* one filter serves about a dozen cells */
        const float clean = filters[i] > 0 ? minf(1, fresh) * (r->airtight ? 1 : 0.35f) : 0;
        r->clean += (clean - r->clean) * (1 - expf(-dt / (clean > r->clean ? 20 : r->airtight ? 240 : 20)));
    }
}
