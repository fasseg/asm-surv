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
#define COURT_END 10.0f                /* the level place in front of a mouth is at most this long */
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

int cave_mouth(const terrain *t, float x, float z) {
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i];
        if (!reaches(c, x, z)) continue;
        const vec3 l = local_dir(sinf(c->yaw), cosf(c->yaw), v3(x - c->pos.x, 0, z - c->pos.z));
        if (fabsf(l.x) < cave_shape_of(c)->mouth_half + 6 && l.z > -CAVE_CRAG - 1 && l.z < COURT_END + 2) return i;
    }
    return -1;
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

int cave_touches(const terrain *t, vec3 center, vec3 half, float yaw) {
    for (int i = 0; i < t->cave_count; i++) {
        const cave *c = &t->caves[i];
        if (hypotf(center.x - c->pos.x, center.z - c->pos.z) > (float)CAVE_REACH + half.x + half.z) continue;
        const cave_shape *sh = cave_shape_of(c);
        const vec3 l = local_dir(sinf(c->yaw), cosf(c->yaw), v3_sub(center, c->pos));
        const float cr = fabsf(cosf(yaw - c->yaw)), sr = fabsf(sinf(yaw - c->yaw)), co = cosf(yaw - c->yaw), si = sinf(yaw - c->yaw);
        for (int k = 0; k < sh->volume_count; k++) {
            const cave_volume *v = &sh->volumes[k];
            const vec3 mid = v3((v->lo.x + v->hi.x) * 0.5f, (v->lo.y + v->hi.y + G) * 0.5f, (v->lo.z + v->hi.z) * 0.5f), d = v3_sub(l, mid);
            const float hx = (v->hi.x - v->lo.x) * 0.5f + G, hy = (v->hi.y + G - v->lo.y) * 0.5f, hz = (v->hi.z - v->lo.z) * 0.5f + G;
            if (fabsf(d.y) >= half.y + hy || fabsf(d.x) >= cr * half.x + sr * half.z + hx || fabsf(d.z) >= sr * half.x + cr * half.z + hz) continue;
            /* and along the box's own sides */
            if (fabsf(co * d.x - si * d.z) >= half.x + cr * hx + sr * hz || fabsf(si * d.x + co * d.z) >= half.z + sr * hx + cr * hz) continue;
            return i;
        }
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

/* ---- where they go ---- */
#define COVER 1.5f                     /* ground over the ceilings behind the crag */
#define COURT 4.0f                     /* the court is at least this long */
#define LOOK 0.5f                      /* the ground is looked at this often, and is off by up to SLACK between */
#define SLACK 0.3f
static inline float ground_by(const terrain *t, float x, float z, float s, float c, float lx, float lz) { return terrain_height(t, x + c * lx + s * lz, z - s * lx + c * lz); }

/* The floor a cave of this shape gets with its mouth at x, z: as high as the ground in front and the cover behind let
 * it be. 0 if that hillside does not take it. */
static int fits(const terrain *t, const cave_shape *sh, float x, float z, float s, float c, float *floor_) {
    const float wide = sh->mouth_half + 1.5f, at_mouth = ground_by(t, x, z, s, c, 0, 0);
    float y = 1e9f;
    for (float lx = -wide; lx <= wide; lx += LOOK) y = minf(y, ground_by(t, x, z, s, c, lx, COURT));
    for (int k = 0; k < sh->volume_count; k++) {
        const cave_volume *v = &sh->volumes[k];
        const float x0 = v->lo.x - G, x1 = v->hi.x + G, z0 = v->lo.z - G, z1 = minf(v->hi.z + G, -CAVE_CRAG);
        if (z0 >= z1) continue;
        const int nx = (int)ceilf((x1 - x0) / LOOK), nz = (int)ceilf((z1 - z0) / LOOK);
        for (int j = 0; j <= nz; j++) for (int i = 0; i <= nx; i++)
            y = minf(y, ground_by(t, x, z, s, c, lerpf(x0, x1, (float)i / (float)nx), lerpf(z0, z1, (float)j / (float)nz)) - v->hi.y - COVER - SLACK);
    }
    /* A face over the mouth that the crag covers, and a court that is no trench */
    const float dig = at_mouth - y;
    if (dig < 1.2f || dig > sh->mouth_top + 2 || y < SEA_LEVEL + (t->map == MAP_DRY ? 4 : 7)) return 0;
    float end = 0;
    for (; end <= COURT_END; end += LOOK) {
        float low = 1e9f;
        for (float lx = -wide; lx <= wide; lx += LOOK) low = minf(low, ground_by(t, x, z, s, c, lx, end));
        if (low <= y + 0.15f) break;
    }
    if (end > COURT_END - 1) return 0;
    /* The hill stands around the crag and is even across it */
    for (float lz = -CAVE_CRAG; lz <= 0; lz += 1.2f) for (float lx = -sh->mouth_half - 3.8f; lx <= sh->mouth_half + 3.8f; lx += 1.3f)
        if (ground_by(t, x, z, s, c, lx, lz) < y + 0.8f - lz * 0.2f) return 0;
    if (fabsf(ground_by(t, x, z, s, c, -sh->mouth_half - 3, 0) - at_mouth) > 1.3f || fabsf(ground_by(t, x, z, s, c, sh->mouth_half + 3, 0) - at_mouth) > 1.3f) return 0;
    /* And one walks up to it from below: nowhere steeper than 40 degrees, no hollow in the way */
    float before = ground_by(t, x, z, s, c, 0, end);
    for (float lz = end + 2; lz <= end + 14; lz += 2) {
        const float here = ground_by(t, x, z, s, c, 0, lz);
        if (before - here > 1.68f || before - here < -0.4f) return 0;
        before = here;
    }
    *floor_ = y;
    return 1;
}
/* Only ever takes ground away: the court runs out where the slope has fallen to its height, and nothing is heaped up */
static void forecourt(terrain *t, const cave *c) {
    const cave_shape *sh = cave_shape_of(c);
    const float s = sinf(c->yaw), co = cosf(c->yaw), wide = sh->mouth_half + 1.5f, level = c->pos.y - 0.05f;
    const float side = clampf((terrain_height(t, c->pos.x, c->pos.z) - c->pos.y) * 2, 3, 7), back = 1.8f;   /* the hill behind the crag stays as it is, to the last sample */
    const int x0 = (int)((c->pos.x + WORLD_HALF) / TERRAIN_STEP), z0 = (int)((c->pos.z + WORLD_HALF) / TERRAIN_STEP), far_ = 12;
    for (int j = maxi(z0 - far_, 0); j <= mini(z0 + far_ + 1, TERRAIN_N - 1); j++) for (int i = maxi(x0 - far_, 0); i <= mini(x0 + far_ + 1, TERRAIN_N - 1); i++) {
        const float dx = (float)i * TERRAIN_STEP - WORLD_HALF - c->pos.x, dz = (float)j * TERRAIN_STEP - WORLD_HALF - c->pos.z;
        const float lx = co * dx - s * dz, lz = s * dx + co * dz;
        const float away = hypotf(maxf(fabsf(lx) - wide, 0) / side, maxf(maxf((-2.5f - lz) / back, (lz - COURT_END) / side), 0));
        float *h = &t->height[j * TERRAIN_N + i];
        *h = lerpf(*h, minf(*h, level), 1 - smoothf(0, 1, away));
    }
}
/* No road, bed or water near where the cave would lie */
static int lonely(const terrain *t, const u8 *road, const u8 *wet, float x, float z, float reach) {
    const int x0 = (int)((x + WORLD_HALF) / TERRAIN_STEP), z0 = (int)((z + WORLD_HALF) / TERRAIN_STEP), n = (int)(reach / TERRAIN_STEP);
    for (int j = maxi(z0 - n, 0); j <= mini(z0 + n, TERRAIN_N - 1); j += 2) for (int i = maxi(x0 - n, 0); i <= mini(x0 + n, TERRAIN_N - 1); i += 2)
        if (road[j * TERRAIN_N + i] | wet[j * TERRAIN_N + i] || t->height[j * TERRAIN_N + i] < SEA_LEVEL + 1) return 0;
    return 1;
}

void caves_place(terrain *t, const world_plan *p, const u8 *road, const u8 *wet) {
    enum { WANTED = 14 };
    static_assert((int)WANTED <= (int)MAX_CAVES);
    /* First one where a newcomer comes by, then the others, as far from each other as the land lets them be */
    static const float apart[] = { 0, 640, 440, 300, CAVE_APART };
    const int camp = p->poi_count && p->pois[0].kind == POI_START;
    const vec3 home = camp ? p->pois[0].pos : v3(0, 0, 0);
    rng r = rng_seed(t->seed ^ 0xca7e5ull);
    t->cave_count = 0;
    if (!cave_shape_count) return;
    for (int pass = camp ? 0 : 1; pass < (int)COUNT(apart) && t->cave_count < WANTED; pass++) for (int tries = 0; tries < (pass ? 40000 : 120000) && t->cave_count < (pass ? WANTED : 1); tries++) {
        float x = rng_range(&r, -WORLD_HALF + 200, WORLD_HALF - 200), z = rng_range(&r, -WORLD_HALF + 200, WORLD_HALF - 200);
        /* Where the start lies on the plain that may be further out than hoped: then the nearest hill it is */
        const float ring = (float)(tries / 8000), turn = rng_range(&r, 0, 2 * PI_F), far_ = rng_range(&r, ring > 1 ? CAVE_EARLY_FAR + (ring - 2) * 100 : CAVE_EARLY_NEAR, ring > 1 ? CAVE_EARLY_FAR + (ring - 1) * 100 : CAVE_EARLY_FAR);
        if (!pass) { x = home.x + far_ * cosf(turn); z = home.z + far_ * sinf(turn); }
        if (fabsf(x) > WORLD_HALF - 200 || fabsf(z) > WORLD_HALF - 200) continue;
        const float gx = (terrain_height(t, x + 6, z) - terrain_height(t, x - 6, z)) / 12, gz = (terrain_height(t, x, z + 6) - terrain_height(t, x, z - 6)) / 12;
        const float steep = hypotf(gx, gz);
        if (steep < 0.4f || steep > 0.84f) continue;                            /* 22 to 40 degrees */
        if (camp && hypotf(x - home.x, z - home.z) < CAVE_EARLY_NEAR) continue;
        int good = 1;
        for (int i = 0; i < t->cave_count && good; i++) good = hypotf(t->caves[i].pos.x - x, t->caves[i].pos.z - z) >= maxf(apart[pass], CAVE_APART);
        for (int i = 0; i < p->poi_count && good; i++) good = hypotf(p->pois[i].pos.x - x, p->pois[i].pos.z - z) > p->pois[i].radius + 90;
        if (!good) continue;
        const float s = -gx / steep, c = -gz / steep;                           /* out of the hill: sine and cosine of the yaw */
        const int first = (int)rng_below(&r, (u32)cave_shape_count);
        for (int k = 0; k < cave_shape_count; k++) {
            const int shape = (first + k) % cave_shape_count;
            const cave_shape *sh = &cave_shapes[shape];
            float y;
            if (!fits(t, sh, x, z, s, c, &y) || !lonely(t, road, wet, x - s * sh->depth * 0.5f, z - c * sh->depth * 0.5f, sh->depth * 0.5f + 30)) continue;
            t->caves[t->cave_count] = (cave){ (u8)shape, 0, v3(x, y, z), atan2f(s, c) };
            forecourt(t, &t->caves[t->cave_count++]);
            break;
        }
    }
    /* Something lives in every other one of those that newcomers do not come by. Never in the first: that one is theirs */
    int far_ones = (int)rng_below(&r, 2);
    for (int i = camp; i < t->cave_count; i++)
        if (!camp || hypotf(t->caves[i].pos.x - home.x, t->caves[i].pos.z - home.z) > CAVE_LAIR_FAR) t->caves[i].lair = far_ones++ & 1;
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
