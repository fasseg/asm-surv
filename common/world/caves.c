/* Caves: where their air lies in the world and what that does to the ground. The shapes are in cave_shapes.c. */
#include "world/caves.h"
#include "world/plan.h"
#include <stdlib.h>

/* ---- the cave of the tests: bunker_shell, 10.2 m square with its door in the +z wall, moved back so that the door is the mouth ---- */
#define TEST_BACK 5.1f
/* Grown by CAVE_GROW they end just inside the outer faces of the walls and the roof: all that is seen from inside is in them */
static const cave_volume test_volumes[] = { { { -4.78f, 0, -9.88f }, { 4.78f, 2.8f, -0.32f } }, { { -0.8f, 0, -0.32f }, { 0.8f, 2.4f, 0 } } };
static const cave_spot test_spots[] = { { CAVE_LOOT, { 3, 0, -8 }, 0 }, { CAVE_ORE, { -4, 0, -5 }, 1.5f }, { CAVE_LAIR, { 0, 0, -6 }, 0 } };
static const cave_shape test_shape = { "bunker_shell", test_volumes, COUNT(test_volumes), test_spots, COUNT(test_spots), 5.1f, 10.2f, 3.12f, 0.8f, 2.4f };

const cave_shape *cave_shape_of(const cave *c) { return c->shape == CAVE_TEST || c->shape >= cave_shape_count ? &test_shape : &cave_shapes[c->shape]; }
vec3 cave_model_pos(const cave *c) { return c->shape == CAVE_TEST ? v3_add(c->pos, yaw_rotate(v3(0, 0, -TEST_BACK), c->yaw)) : c->pos; }

/* ---- air ---- */
#define G CAVE_GROW
#define EDGE 1e-3f                     /* a ray is looked at this far past a side, on which it would be neither in nor out */
static inline int reaches(const cave *c, float x, float z) { const float dx = x - c->pos.x, dz = z - c->pos.z; return dx * dx + dz * dz < (float)(CAVE_REACH * CAVE_REACH); }
/* The floor is not grown: the ground in front of the mouth lies at its height and must stay */
static inline int over(const cave_volume *v, float lx, float lz) { return lx > v->lo.x - G && lx < v->hi.x + G && lz > v->lo.z - G && lz < v->hi.z + G; }
static inline int inside(const cave_volume *v, vec3 l) { return over(v, l.x, l.z) && l.y >= v->lo.y && l.y < v->hi.y + G; }
static inline vec3 local_dir(float s, float c, vec3 d) { return v3(c * d.x - s * d.z, d.y, s * d.x + c * d.z); }

int caves_air(const terrain *t, vec3 from, float range, cave_box *out, int max) {
    int n = 0; float last = -1;
    for (;;) {                                                  /* the nearest first: they matter most if not all fit */
        const cave *c = 0; float least = range;
        for (int i = 0; i < t->cave_count; i++) {
            const float far_ = hypotf(t->caves[i].pos.x - from.x, t->caves[i].pos.z - from.z);
            if (far_ > last && far_ <= least) { least = far_; c = &t->caves[i]; }
        }
        if (!c) return n;
        last = least;
        const cave_shape *sh = cave_shape_of(c);
        if (n + sh->volume_count > max) return n;
        const float s = sinf(c->yaw), co = cosf(c->yaw);
        for (int k = 0; k < sh->volume_count; k++) {
            const vec3 lo = v3(sh->volumes[k].lo.x - G, sh->volumes[k].lo.y, sh->volumes[k].lo.z - G), hi = v3_add(sh->volumes[k].hi, v3(G, G, G));
            const vec3 mid = v3_mul(v3_add(lo, hi), 0.5f);
            out[n++] = (cave_box){ v3(c->pos.x + co * mid.x + s * mid.z, c->pos.y + mid.y, c->pos.z - s * mid.x + co * mid.z), s, v3_mul(v3_sub(hi, lo), 0.5f), co };
        }
    }
}

int cave_in(const terrain *t, vec3 pos) {
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i];
        if (!reaches(c, pos.x, pos.z)) continue;
        const cave_shape *sh = cave_shape_of(c);
        const vec3 l = local_dir(sinf(c->yaw), cosf(c->yaw), v3_sub(pos, c->pos));
        for (int k = 0; k < sh->volume_count; k++) if (inside(sh->volumes + k, l)) return i;
    }
    return -1;
}

float cave_floor(const terrain *t, vec3 pos, float surface) {
    enum { MOST = 32 };                                         /* the real shapes have 13 over one place at most, see test_caves */
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i];
        if (!reaches(c, pos.x, pos.z)) continue;
        const cave_shape *sh = cave_shape_of(c);
        const vec3 l = local_dir(sinf(c->yaw), cosf(c->yaw), v3_sub(pos, c->pos));
        float lo[MOST], hi[MOST]; int n = 0;                    /* the air over and under this place */
        for (int k = 0; k < sh->volume_count && n < MOST; k++)
            if (over(sh->volumes + k, l.x, l.z)) { lo[n] = c->pos.y + sh->volumes[k].lo.y; hi[n++] = c->pos.y + sh->volumes[k].hi.y + G; }
        if (!n) continue;
        int air = pos.y >= surface;
        for (int k = 0; k < n; k++) air |= pos.y >= lo[k] && pos.y < hi[k];
        if (!air) {                                             /* stuck in rock: up to where it ends, a cave's floor or the surface */
            float top = surface;
            for (int k = 0; k < n; k++) if (lo[k] > pos.y) top = minf(top, lo[k]);
            return top;
        }
        float under = minf(surface, pos.y);                     /* down through air to the rock below */
        for (int again = 1; again;) {
            again = 0;
            for (int k = 0; k < n; k++) if (lo[k] < under && under <= hi[k]) { under = lo[k]; again = 1; }
        }
        return under;
    }
    return surface;
}
float terrain_floor(const terrain *t, vec3 pos) {
    const float surface = terrain_height(t, pos.x, pos.z);
    return t->cave_count ? cave_floor(t, pos, surface) : surface;
}

float cave_through(const terrain *t, vec3 o, vec3 d, float at, float max_t, vec3 *normal) {
    const vec3 first = v3_mad(o, d, at + EDGE);
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i];
        if (!reaches(c, first.x, first.z)) continue;
        const cave_shape *sh = cave_shape_of(c);
        const float s = sinf(c->yaw), co = cosf(c->yaw);
        const vec3 lo3 = local_dir(s, co, v3_sub(o, c->pos)), ld = local_dir(s, co, d);       /* the ray in the cave's frame */
        const float *const from = &lo3.x, *const dir = &ld.x;
        float now = at; int axis = -1;
        /* From volume to volume while the ray is in one of them: on through the one it stays in longest */
        for (int step = 0; step < 48; step++) {
            const vec3 q = v3_mad(lo3, ld, now + EDGE);
            float far_ = -1; int side_ = -1;
            for (int k = 0; k < sh->volume_count; k++) {
                if (!inside(sh->volumes + k, q)) continue;
                const float low[3] = { sh->volumes[k].lo.x - G, sh->volumes[k].lo.y, sh->volumes[k].lo.z - G }, high[3] = { sh->volumes[k].hi.x + G, sh->volumes[k].hi.y + G, sh->volumes[k].hi.z + G };
                float out = 1e30f; int a_ = -1;
                for (int a = 0; a < 3; a++) {
                    if (fabsf(dir[a]) < 1e-9f) continue;
                    const float side = ((dir[a] > 0 ? high[a] : low[a]) - from[a]) / dir[a];
                    if (side < out) { out = side; a_ = a; }
                }
                if (out > far_) { far_ = out; side_ = a_; }
            }
            if (far_ < 0) break;
            axis = side_;
            now = maxf(now + EDGE, far_);
            if (now >= max_t) return max_t;
        }
        if (axis < 0) continue;
        float n[3] = { 0, 0, 0 };
        n[axis] = dir[axis] > 0 ? -1 : 1;
        *normal = yaw_rotate(v3(n[0], n[1], n[2]), c->yaw);
        return now;
    }
    return at;
}

/* ---- the cave of the tests ---- */
int cave_test_add(terrain *t, float x, float z, float yaw) {
    if (t->cave_count == MAX_CAVES) return -1;
    const cave c = { CAVE_TEST, 0, v3(x, terrain_height(t, x, z), z), yaw };
    /* A level place in front of the door, a little below the floor so that the floor is what shows. It ends just
     * behind the door: the hill over the room stays as it is. */
    const float s = sinf(yaw), co = cosf(yaw), wide = test_shape.mouth_half + 1.5f, deep = 1.75f, skirt = 5;
    const int x0 = (int)((x + WORLD_HALF) / TERRAIN_STEP), z0 = (int)((z + WORLD_HALF) / TERRAIN_STEP), far_ = 8;
    for (int j = maxi(z0 - far_, 0); j <= mini(z0 + far_ + 1, TERRAIN_N - 1); j++) for (int i = maxi(x0 - far_, 0); i <= mini(x0 + far_ + 1, TERRAIN_N - 1); i++) {
        const float dx = (float)i * TERRAIN_STEP - WORLD_HALF - x, dz = (float)j * TERRAIN_STEP - WORLD_HALF - z;
        const float lx = co * dx - s * dz, lz = s * dx + co * dz;
        const float away = hypotf(maxf(fabsf(lx) - wide, 0), maxf(fabsf(lz - 1.25f) - deep, 0));
        float *h = &t->height[j * TERRAIN_N + i];
        *h = lerpf(c.pos.y - 0.05f, *h, smoothf(0, skirt, away));
    }
    t->caves[t->cave_count] = c;
    return t->cave_count++;
}

int cave_test_site(const terrain *t, vec3 *pos, float *yaw) {
    poi pois[MAX_POIS];
    const int count = terrain_pois(t, pois);
    const vec3 home = count ? pois[0].pos : v3(0, 0, 0);
    for (float ring = 120; ring < 1600; ring += 8) for (int k = 0; k < (int)(ring * 0.8f); k++) {
        const float a = (float)k / (ring * 0.8f) * 2 * PI_F, x = home.x + ring * cosf(a), z = home.z + ring * sinf(a);
        if (fabsf(x) > WORLD_HALF - 100 || fabsf(z) > WORLD_HALF - 100) continue;
        const float y = terrain_height(t, x, z), gx = (terrain_height(t, x + 6, z) - terrain_height(t, x - 6, z)) / 12, gz = (terrain_height(t, x, z + 6) - terrain_height(t, x, z - 6)) / 12;
        const float steep = hypotf(gx, gz);
        if (y < SEA_LEVEL + 4 || steep < 0.53f || steep > 0.62f) continue;       /* 28 to 32 degrees */
        const float ox = -gx / steep, oz = -gz / steep;                         /* out of the hill */
        int good = 1;
        for (int i = 0; i < count && good; i++) good = hypotf(pois[i].pos.x - x, pois[i].pos.z - z) > pois[i].radius + 40;
        /* An even slope over the room, to both sides and some way down in front */
        for (int back = -8; back <= 12 && good; back += 2) for (int side = -6; side <= 6 && good; side += 6) {
            const float px = x - ox * (float)back + oz * (float)side, pz = z - oz * (float)back - ox * (float)side;
            good = fabsf(terrain_height(t, px, pz) - y - steep * (float)back) < 0.9f;
        }
        if (!good) continue;
        *pos = v3(x, y, z); *yaw = atan2f(ox, oz);
        return 1;
    }
    return 0;
}
