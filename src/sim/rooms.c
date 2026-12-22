/* Rooms: closed groups of 3 x 3 x 3 m cells between walls, floors and roofs, with their own air.
 *
 * Every group of pieces that shares a building grid gets a cell map in its own frame. A face between two cells is open,
 * leaky (a bare doorway, an open door, a wall that isn't airtight) or sealed. Whatever the outside can't reach through open
 * faces is a room, and it is airtight when no leaky face leads out, also not by way of other rooms.
 * A roof closes the cell it stands in at the top, at its low edge and at its gables; the high edge needs a wall or another roof. */
#include "sim/sim.h"
#include <stdlib.h>

enum { OPEN, LEAKY, SEALED };
enum { MAX_CELLS = 1 << 18, MAX_CLUSTERS = 512, HASH_SIZE = 8192, PERIOD = 30 };
#define CELL 3.0f
#define TOL 0.25f

typedef struct cluster { vec3 pos; float yaw, s, c; int lo[3], dim[3], first; } cluster;  /* x, level, z */
typedef struct found { vec3 at, min, max; u16 cells; u8 leaky; } found;

/* Derived from the pieces, see sim_key. */
static struct {
    u32 key;
    cluster clusters[MAX_CLUSTERS]; int cluster_count, cell_count;
    u16 map[MAX_CELLS];                                          /* room index + 1, or 0 */
    found rooms[MAX_ROOMS]; int room_count;
} R;

/* Only used while mapping. */
static struct {
    int next[MAX_PIECES], head[HASH_SIZE], list[MAX_PIECES];
    u8 seen[MAX_PIECES];
    int at[MAX_PIECES][3];                                       /* half cells on x and z, whole levels */
    u8 floor[MAX_CELLS], west[MAX_CELLS], north[MAX_CELLS], roof[MAX_CELLS]; /* faces at -y, -x, -z. roof: state * 4 + direction of the high edge */
    int stack[MAX_CELLS];
    u16 up[MAX_ROOMS + 1];
} M;

static vec3 to_local(const cluster *k, vec3 p) {
    const vec3 d = v3_sub(p, k->pos);
    return v3(k->c * d.x - k->s * d.z, d.y, k->s * d.x + k->c * d.z);
}
static vec3 to_world(const cluster *k, vec3 v) { return v3_add(k->pos, v3(k->c * v.x + k->s * v.z, v.y, -k->s * v.x + k->c * v.z)); }
static u32 hash_at(int x, int z) { return hash_u32((u32)x * 73856093u ^ (u32)z * 19349663u) % HASH_SIZE; }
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

/* Lists all pieces joined to the seed, by distance on the common grid. */
static int collect(const sim *s, cluster *k, int seed) {
    const piece *p0 = &s->pieces[seed];
    *k = (cluster){ .pos = p0->pos, .yaw = p0->yaw, .s = sinf(p0->yaw), .c = cosf(p0->yaw) };
    int n = 0;
    M.list[n++] = seed;
    M.seen[seed] = 1;
    memset(M.at[seed], 0, sizeof M.at[seed]);
    for (int i = 0; i < n; i++) {
        const int a = M.list[i];
        const int gx = grid(s->pieces[a].pos.x), gz = grid(s->pieces[a].pos.z);
        for (int z = gz - 1; z <= gz + 1; z++) for (int x = gx - 1; x <= gx + 1; x++)
            for (int b = M.head[hash_at(x, z)]; b >= 0; b = M.next[b]) {
                if (M.seen[b] || !on_lattice(k, &s->pieces[b], M.at[b])) continue;
                const int dx = abs(M.at[b][0] - M.at[a][0]), dy = abs(M.at[b][1] - M.at[a][1]), dz = abs(M.at[b][2] - M.at[a][2]);
                if (dx > 2 || dy > 1 || dz > 2) continue;
                M.seen[b] = 1;
                M.list[n++] = b;
            }
    }
    return n;
}

static void raise(u8 *face, int state) { if (*face < state) *face = (u8)state; }

static void mark(const sim *s, const cluster *k, int i, int sx, int sxy) {
    const piece *p = &s->pieces[i];
    const piece_def *d = &s->c->pieces[p->def];
    const int hx = M.at[i][0], hz = M.at[i][2], odd_x = hx & 1, odd_z = hz & 1;
    const int cell = k->first + ((hx + odd_x) / 2 - k->lo[0]) + ((hz + odd_z) / 2 - k->lo[2]) * sx + (M.at[i][1] - k->lo[1]) * sxy;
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
    R.map[start] = value;
    while (n) {
        const int cell = M.stack[--n], at = cell - k->first;
        const int x = at % k->dim[0], z = at / k->dim[0] % k->dim[2], y = at / (k->dim[0] * k->dim[2]);
        const int ok[6] = { z > 0, x > 0, z < k->dim[2] - 1, x < k->dim[0] - 1, y > 0, y < k->dim[1] - 1 };
        cells++;
        for (int d = 0; d < 6; d++) {
            const int other = cell + step[d];
            if (!ok[d] || R.map[other] || face(cell, other, d) != OPEN) continue;
            R.map[other] = value;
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

static void map_cluster(const sim *s, cluster *k, int n) {
    int lo[3] = { 1 << 20, 1 << 20, 1 << 20 }, hi[3] = { -(1 << 20), -(1 << 20), -(1 << 20) };
    for (int i = 0; i < n; i++) for (int a = 0; a < 3; a++) {
        const int v = M.at[M.list[i]][a];
        lo[a] = mini(lo[a], a == 1 ? v : v >> 1);
        hi[a] = maxi(hi[a], a == 1 ? v : (v + 1) >> 1);
    }
    i64 cells = 1;
    for (int a = 0; a < 3; a++) { k->lo[a] = lo[a] - 1; k->dim[a] = hi[a] - lo[a] + 3; cells *= k->dim[a]; }
    if (R.cluster_count >= MAX_CLUSTERS || R.cell_count + cells > MAX_CELLS) return;       /* absurdly spread out: no rooms there */
    k->first = R.cell_count;
    const size_t size = (size_t)cells;
    memset(M.floor + k->first, 0, size); memset(M.west + k->first, 0, size); memset(M.north + k->first, 0, size); memset(M.roof + k->first, 0, size);
    memset(R.map + k->first, 0, size * sizeof R.map[0]);
    for (int i = 0; i < n; i++) mark(s, k, M.list[i], k->dim[0], k->dim[0] * k->dim[2]);
    flood(k, k->first, OUTSIDE);
    const int before = R.room_count, sx = k->dim[0], sxz = k->dim[0] * k->dim[2];
    for (int c = 0; c < (int)cells; c++) {
        if (R.map[k->first + c]) continue;
        if (R.room_count >= MAX_ROOMS) { flood(k, k->first + c, OUTSIDE); continue; }
        found *r = &R.rooms[R.room_count++];
        const int size_of = flood(k, k->first + c, (u16)R.room_count);
        *r = (found){ .at = cell_center(k, c % sx, c / sxz, c / sx % k->dim[2]), .min = v3(1e9f, 1e9f, 1e9f), .max = v3(-1e9f, -1e9f, -1e9f), .cells = (u16)mini(size_of, 0xffff) };
    }
    if (R.room_count > before) {
        for (int i = before; i <= R.room_count; i++) M.up[i] = (u16)i;
        const int step[3] = { sx, 1, sxz }, dir[3] = { 2, 3, 5 };
        /* A leak spreads through leaky faces between rooms, so those rooms are judged together. */
        for (int pass = 0; pass < 2; pass++) for (int c = 0; c < (int)cells; c++) {
            const int cell = k->first + c, a = R.map[cell];
            for (int f = 0; f < 3; f++) {
                if (cell + step[f] >= k->first + (int)cells) continue;
                const int b = R.map[cell + step[f]];
                if (a == b || (a == OUTSIDE && b == OUTSIDE) || face(cell, cell + step[f], dir[f]) != LEAKY) continue;
                if (!pass && a != OUTSIDE && b != OUTSIDE) M.up[root((u16)(a - 1))] = root((u16)(b - 1));
                if (pass && (a == OUTSIDE || b == OUTSIDE)) R.rooms[root((u16)((a == OUTSIDE ? b : a) - 1))].leaky = 1;
            }
        }
        for (int i = before; i < R.room_count; i++) R.rooms[i].leaky |= R.rooms[root((u16)i)].leaky;
        for (int c = 0; c < (int)cells; c++) {
            const int m = R.map[k->first + c];
            if (m == OUTSIDE) { R.map[k->first + c] = 0; continue; }
            found *r = &R.rooms[m - 1];
            const vec3 at = cell_center(k, c % sx, c / sxz, c / sx % k->dim[2]);
            const float e = 1.5f * (fabsf(k->s) + fabsf(k->c));
            r->min = v3(minf(r->min.x, at.x - e), minf(r->min.y, at.y - 1.5f), minf(r->min.z, at.z - e));
            r->max = v3(maxf(r->max.x, at.x + e), maxf(r->max.y, at.y + 1.5f), maxf(r->max.z, at.z + e));
        }
        R.clusters[R.cluster_count++] = *k;
        R.cell_count += (int)cells;
    }
}

static void map_all(const sim *s) {
    R.cluster_count = R.cell_count = R.room_count = 0;
    R.key = s->derived_key;
    memset(M.head, 0xff, sizeof M.head);
    for (int i = s->piece_top - 1; i >= 0; i--) {
        const piece *p = &s->pieces[i];
        M.seen[i] = !p->used || !encloses(&s->c->pieces[p->def]);
        if (M.seen[i]) continue;
        const u32 h = hash_at(grid(p->pos.x), grid(p->pos.z));
        M.next[i] = M.head[h];
        M.head[h] = i;
    }
    for (int i = 0; i < s->piece_top; i++) {
        const int shape = M.seen[i] ? SHAPE_PROP : s->c->pieces[s->pieces[i].def].shape;
        if (shape != SHAPE_FOUNDATION && shape != SHAPE_FLOOR) continue;                   /* a room has a floor */
        cluster k;
        const int n = collect(s, &k, i);
        if (n >= 6) map_cluster(s, &k, n);
    }
}

const room *room_at(const sim *s, vec3 pos) {
    if (!s->derived_key || !s->room_count) return 0;
    if (R.key != s->derived_key) map_all(s);
    for (int i = 0; i < R.cluster_count; i++) {
        const cluster *k = &R.clusters[i];
        const vec3 l = to_local(k, pos);
        const int x = (int)floorf(l.x / CELL + 0.5f) - k->lo[0], y = (int)floorf((l.y + 0.05f) / CELL) - k->lo[1], z = (int)floorf(l.z / CELL + 0.5f) - k->lo[2];
        if (x < 0 || y < 0 || z < 0 || x >= k->dim[0] || y >= k->dim[1] || z >= k->dim[2]) continue;
        const int m = R.map[k->first + x + (z + y * k->dim[2]) * k->dim[0]];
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

/* New rooms take over the air of the smallest old one at their place. */
static void rooms_update(sim *s) {
    static room old[MAX_ROOMS];
    const int old_count = s->room_count;
    memcpy(old, s->rooms, sizeof old);
    sim_key(s);
    map_all(s);
    memset(s->rooms, 0, sizeof s->rooms);
    s->room_count = R.room_count;
    for (int i = 0; i < R.room_count; i++) {
        const found *f = &R.rooms[i];
        room *r = &s->rooms[i];
        r->used = 1; r->airtight = !f->leaky; r->cells = f->cells; r->min = f->min; r->max = f->max;
        r->temperature = outside_air(s, f->at);
        int best = MAX_CELLS;
        for (int k = 0; k < old_count; k++) {
            const room *o = &old[k];
            if (!o->used || o->cells >= best || f->at.x < o->min.x || f->at.y < o->min.y || f->at.z < o->min.z || f->at.x > o->max.x || f->at.y > o->max.y || f->at.z > o->max.z) continue;
            best = o->cells;
            r->temperature = o->temperature; r->clean = o->clean; r->heated = o->heated;
        }
    }
    /* Which sides of a piece are indoors: walls 1 = local +z, 2 = local -z; floors and roofs 1 = above, 2 = below. */
    for (int i = 0; i < s->piece_top; i++) {
        piece *p = &s->pieces[i];
        if (!p->used) continue;
        const piece_def *d = &s->c->pieces[p->def];
        p->room_sides = 0;
        if (!encloses(d)) continue;
        const int flat = d->shape == SHAPE_FOUNDATION || d->shape == SHAPE_FLOOR || d->shape == SHAPE_ROOF;
        const vec3 up = v3(0, 1, 0), out = yaw_rotate(v3(0, 0, 0.6f), p->yaw);
        const vec3 a = flat ? v3_add(p->pos, up) : v3_add(v3_add(p->pos, up), out), b = flat ? v3_sub(p->pos, up) : v3_sub(v3_add(p->pos, up), out);
        p->room_sides = (u8)((room_at(s, a) != 0) | (room_at(s, b) != 0) << 1);
    }
    s->rooms_dirty = 0;
}

void rooms_tick(sim *s) {
    if (s->rooms_dirty && !s->structure_dirty) rooms_update(s);      /* not while pieces are still falling */
    if (s->tick % PERIOD || !s->room_count) return;
    static float heat[MAX_ROOMS], filters[MAX_ROOMS];
    const float dt = PERIOD * SIM_DT * (s->player.life.sleeping ? SLEEP_RATE : 1);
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
