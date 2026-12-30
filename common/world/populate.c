/* Fills the region: each POI is built from props with loot inside, then nature is scattered around them. */
#include "sim/content.h"
#include "world/plan.h"
#include "world/caves.h"
#include <stdlib.h>

/* A mask over the region, one cell per 2 m sample square. */
enum { MASK_ROAD = 1, MASK_BUILT = 2, MASK_THING = 4, MAX_SOLIDS = 512 };
#define LIE_STEEPEST 0.927f             /* the least `up.y` of what lies on a slope: 22 degrees */
#define ROCK_STEEPEST 0.94f             /* a rock leans with its slope up to 20 degrees and is dug in from there */
#define LOG_STEEPEST 0.7f               /* logs, branches, mounds: as the ground goes, wherever anything grows */
#define LEAN_STEP 0.3f                  /* height of the steps a leaning prop's physics boxes are cut into */

typedef struct solid { float x, z, hx, hz, s, c; } solid;       /* footprint in the world */
typedef struct builder {
    world_layout *out; const terrain *t; const content *c; const world_plan *plan;
    u8 *mask; rng r;
    const poi *site; int site_index;
    solid solids[MAX_SOLIDS]; int solid_count;
} builder;
typedef struct place { vec3 pos; float yaw; } place;            /* a frame: POI or building */

static place in(place f, float x, float y, float z, float yaw) { return (place){ v3_add(f.pos, yaw_rotate(v3(x, y, z), f.yaw)), f.yaw + yaw }; }
static float ground_at(const builder *b, float x, float z) { return terrain_height(b->t, x, z); }

static void prop_at(builder *b, const char *id, place at, float scale) {
    const int m = content_find_model(b->c, id);
    if (m < 0 || b->out->prop_count == MAX_PROPS) return;
    b->out->props[b->out->prop_count++] = (prop){ (u16)m, b->site ? (u16)b->site_index : NO_POI, at.pos, at.yaw, scale, { 0, 1, 0 } };
}
static float reach_of(const model_def *m, const content *c, float *hx, float *hz) {
    *hx = *hz = 0.3f;
    for (int i = 0; i < m->box_count; i++) {
        const box *q = c->boxes + m->box_first + i;
        *hx = maxf(*hx, fabsf(q->center.x) + q->half.x); *hz = maxf(*hz, fabsf(q->center.z) + q->half.z);
    }
    return sqrtf(*hx * *hx + *hz * *hz);
}
static int crosses(const solid *a, const solid *b, float gap) {
    const float dx = b->x - a->x, dz = b->z - a->z, cc = fabsf(a->c * b->c + a->s * b->s), ss = fabsf(a->s * b->c - a->c * b->s);
    return fabsf(a->c * dx - a->s * dz) < a->hx + b->hx * cc + b->hz * ss + gap && fabsf(a->s * dx + a->c * dz) < a->hz + b->hx * ss + b->hz * cc + gap
        && fabsf(b->c * dx - b->s * dz) < b->hx + a->hx * cc + a->hz * ss + gap && fabsf(b->s * dx + b->c * dz) < b->hz + a->hx * ss + a->hz * cc + gap;
}
static u8 *mask_at(const builder *b, float x, float z) {
    return b->mask + clampi((int)((z + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 2) * TERRAIN_N + clampi((int)((x + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 2);
}
static int on_mask(const builder *b, const solid *s, u8 bits) {
    const int nx = (int)ceilf(s->hx) , nz = (int)ceilf(s->hz);
    for (int j = -nz; j <= nz; j++) for (int i = -nx; i <= nx; i++) {
        const float lx = s->hx * (float)i / (float)nx, lz = s->hz * (float)j / (float)nz;
        if (*mask_at(b, s->x + s->c * lx + s->s * lz, s->z - s->s * lx + s->c * lz) & bits) return 1;
    }
    return 0;
}
static void mark(builder *b, const solid *s, float margin, u8 bits) {
    const float hx = s->hx + margin, hz = s->hz + margin; const int nx = (int)ceilf(hx * 1.5f), nz = (int)ceilf(hz * 1.5f);
    for (int j = -nz; j <= nz; j++) for (int i = -nx; i <= nx; i++) {
        const float lx = hx * (float)i / (float)nx, lz = hz * (float)j / (float)nz;
        *mask_at(b, s->x + s->c * lx + s->s * lz, s->z - s->s * lx + s->c * lz) |= bits;
    }
}
/* Puts something with a footprint on the ground if there is room. `road_ok`: wrecks may stand on roads. */
static int put(builder *b, const char *id, place at, float gap, int road_ok) {
    const int m = content_find_model(b->c, id);
    if (m < 0 || b->solid_count == MAX_SOLIDS) return 0;
    solid s = { .x = at.pos.x, .z = at.pos.z, .s = sinf(at.yaw), .c = cosf(at.yaw) };
    reach_of(b->c->models + m, b->c, &s.hx, &s.hz);
    if (b->site && hypotf(s.x - b->site->pos.x, s.z - b->site->pos.z) > b->site->radius * 0.96f) return 0;
    if (!road_ok && on_mask(b, &s, MASK_ROAD)) return 0;
    for (int i = 0; i < b->solid_count; i++) if (crosses(&s, b->solids + i, gap)) return 0;
    b->solids[b->solid_count++] = s;
    mark(b, &s, 1.2f, MASK_BUILT);
    prop_at(b, id, at, 1);
    return 1;
}
/* The plane through the ground under the four corners of a footprint: its height in the middle and its normal.
 * Returns how far the corners are off it, which is the ground's twist. */
static float ground_plane(const terrain *t, place at, float hx, float hz, float *height, vec3 *up) {
    float h[4];
    for (int i = 0; i < 4; i++) { const vec3 c = yaw_rotate(v3(i & 1 ? hx : -hx, 0, i & 2 ? hz : -hz), at.yaw); h[i] = terrain_height(t, at.pos.x + c.x, at.pos.z + c.z); }
    const float along_x = (h[1] + h[3] - h[0] - h[2]) / (4 * hx), along_z = (h[2] + h[3] - h[0] - h[1]) / (4 * hz);
    *height = (h[0] + h[1] + h[2] + h[3]) / 4;
    *up = yaw_rotate(v3_norm(v3(-along_x, 1, -along_z)), at.yaw);
    return fabsf(h[0] - h[1] - h[2] + h[3]) / 4;
}
/* The same way as `up`, but no steeper than up.y = least */
static vec3 lean_at_most(vec3 up, float least) {
    if (up.y >= least) return up;
    const float flat = sqrtf(1 - up.y * up.y), most = sqrtf(1 - least * least);
    return v3(up.x * most / flat, least, up.z * most / flat);
}
/* How high something with this footprint may stand at `at`, turned and leant, so that nowhere its lower edge is above the
 * ground. The edge is the rim of the footprint a little inside, which is where the scans of stones meet the ground. */
static float seat_height(const terrain *t, place at, vec3 up, float hx, float hz) {
    const quat turn = prop_turn(&(prop){ .yaw = at.yaw, .up = up });
    float y = 1e9f;
    for (int i = 0; i < 64; i++) {                             /* twice around, further in the second time: cliffs have edges */
        const float a = (float)i * (PI_F / 16), s = sinf(a), c = cosf(a), out = i < 32 ? 0.88f / sqrtf(maxf(fabsf(s), fabsf(c))) : 0.8f;     /* between an oval and its box */
        const vec3 q = quat_rotate(turn, v3(hx * s * out, 0, hz * c * out));
        y = minf(y, terrain_height(t, at.pos.x + q.x, at.pos.z + q.z) - q.y);
    }
    return y;
}
/* Scenery on uneven or flat ground, sunk a little. What lies on the ground takes its slope: a wreck that stood level on a
 * hill would be buried at one end and float at the other. Where and whether it stands is decided as before the slope was
 * looked at, so that the rest of a world stays as it was. */
static int stand(builder *b, const char *id, place f, float x, float z, float yaw, int road_ok) {
    place at = in(f, x, 0, z, yaw); at.pos.y = ground_at(b, at.pos.x, at.pos.z) - 0.04f;
    const int m = content_find_model(b->c, id);
    if (m < 0 || !b->c->models[m].lies) return put(b, id, at, 0.3f, road_ok);
    float hx, hz, height; vec3 up; reach_of(b->c->models + m, b->c, &hx, &hz);
    /* A twisted ground carries it on two corners: down it goes until those are in */
    float sink = 0.05f + ground_plane(b->t, at, hx * 0.85f, hz * 0.85f, &height, &up);
    if (up.y < LIE_STEEPEST) {              /* steeper than anything lies: as steep as it goes, dug in uphill */
        const float flat = sqrtf(1 - up.y * up.y), most = sqrtf(1 - LIE_STEEPEST * LIE_STEEPEST);
        const vec3 down = yaw_rotate(v3(up.x / flat, 0, up.z / flat), -at.yaw);
        sink += (flat / up.y - most / LIE_STEEPEST) * (fabsf(down.x) * hx + fabsf(down.z) * hz) * 0.85f;
        up = lean_at_most(up, LIE_STEEPEST);
    }
    /* Flat tyres and soft ground: nothing stands quite as the slope has it. Not from the dice, which the rest of the world shares */
    const u32 h = hash_u32((u32)(int)(at.pos.x * 16) * 73856093u ^ (u32)(int)(at.pos.z * 16) * 19349663u);
    up = v3_norm(v3_add(up, yaw_rotate(v3(((float)(h & 255) / 255 - 0.5f) * 0.05f, 0, ((float)(h >> 8 & 255) / 255 - 0.5f) * 0.02f), at.yaw)));
    at.pos.y = height - sink;
    const int before = b->out->prop_count;
    if (!put(b, id, at, 0.3f, road_ok)) return 0;
    if (b->out->prop_count > before) b->out->props[before].up = up;
    return 1;
}

/* ---- loot ---- */
/* The best table whose id contains one of the words, tried in order. Tables for creatures never fill containers. */
static int table_for(const builder *b, const char *const *words) {
    for (; *words; words++) for (int i = 0; i < b->c->loot_count; i++) if (strstr(b->c->loot[i].id, *words) && strncmp(b->c->loot[i].id, "creature", 8)) return i;
    for (int i = 0; i < b->c->loot_count; i++) if (strncmp(b->c->loot[i].id, "creature", 8)) return i;
    return -1;
}
typedef enum theme { LOOT_HOME, LOOT_KITCHEN, LOOT_TOOLS, LOOT_FUEL, LOOT_MEDICAL, LOOT_ARMS, LOOT_TECH, LOOT_CLIMATE, LOOT_CAMP, LOOT_BODY, LOOT_SAFE, LOOT_CRATE } theme;
static void loot_at(builder *b, theme k, place at) {
    static const char *const words[][5] = {
        [LOOT_HOME] = { "loot_locker", "locker", "crate" }, [LOOT_KITCHEN] = { "kitchen", "food", "crate" }, [LOOT_TOOLS] = { "industrial", "toolbox", "tool" },
        [LOOT_FUEL] = { "barrel", "fuel", "toolbox" }, [LOOT_MEDICAL] = { "hospital", "medkit", "med" }, [LOOT_ARMS] = { "military", "weapon", "locker" },
        [LOOT_TECH] = { "electronics", "tech", "locker" }, [LOOT_CLIMATE] = { "climate", "electronics", "safe" }, [LOOT_CAMP] = { "camp", "crate" },
        [LOOT_BODY] = { "corpse", "camp" }, [LOOT_SAFE] = { "safe", "military" }, [LOOT_CRATE] = { "loot_crate", "crate" },
    };
    const int table = table_for(b, words[k]);
    if (table < 0 || b->out->loot_count == MAX_LOOT) return;
    b->out->loot[b->out->loot_count++] = (loot_spawn){ (u16)table, b->site ? (u16)b->site_index : NO_POI, at.pos, at.yaw };
}
static void loot_outside(builder *b, theme k, place f, float x, float z, float yaw) {
    place at = in(f, x, 0, z, yaw); at.pos.y = ground_at(b, at.pos.x, at.pos.z);
    solid s = { .x = at.pos.x, .z = at.pos.z, .hx = 0.5f, .hz = 0.4f, .s = sinf(at.yaw), .c = cosf(at.yaw) };
    for (int i = 0; i < b->solid_count; i++) if (crosses(&s, b->solids + i, 0.1f)) return;
    if (b->solid_count == MAX_SOLIDS) return;
    b->solids[b->solid_count++] = s; mark(b, &s, 0.8f, MASK_BUILT);
    loot_at(b, k, at);
}

/* ---- buildings with rooms ----
 * Furniture stands on slots along the walls, `f` is the building with the door at local +z. */
#define FLOOR 0.0f
static int chance(builder *b, float p) { return rng_f(&b->r) < p; }
static float some(builder *b, float v) { return rng_range(&b->r, -v, v); }
static void inside(builder *b, const char *id, place f, float x, float z, float yaw) { prop_at(b, id, in(f, x, FLOOR, z, yaw + some(b, 0.06f)), 1); }
static void loot_inside(builder *b, theme k, place f, float x, float z, float yaw) { loot_at(b, k, in(f, x, FLOOR, z, yaw + some(b, 0.2f))); }

/* 8 x 7 m */
static void house_rooms(builder *b, place f) {
    if (chance(b, 0.5f)) {                              /* one room to live in */
        inside(b, "bed", f, -3.2f, -2.2f, 0); inside(b, "table", f, 2.7f, -2.6f, 0); if (chance(b, 0.7f)) inside(b, "chair", f, 2.4f, -1.7f, 0.4f);
        if (chance(b, 0.6f)) inside(b, "shelf", f, 3.65f, 0.6f, PI_F / 2);
        if (chance(b, 0.7f)) loot_inside(b, LOOT_HOME, f, -0.9f, -3.05f, 0);
        if (chance(b, 0.6f)) loot_inside(b, LOOT_KITCHEN, f, 0.9f, -2.9f, 0);
    } else {                                            /* a kitchen, half stripped */
        inside(b, "shelf", f, -3.65f, -1.5f, PI_F / 2); if (chance(b, 0.6f)) inside(b, "shelf", f, -3.65f, 0.4f, PI_F / 2);
        inside(b, "table", f, 0.4f, -1.2f, 0.3f); inside(b, "chair", f, 1.7f, -1.4f, 1.2f); if (chance(b, 0.5f)) inside(b, "chair", f, -0.9f, -1.0f, -1.4f);
        if (chance(b, 0.8f)) loot_inside(b, LOOT_KITCHEN, f, 3.2f, -2.8f, 0);
        if (chance(b, 0.35f)) loot_inside(b, LOOT_TOOLS, f, 3.3f, 1.6f, PI_F / 2);
        if (chance(b, 0.2f)) loot_inside(b, LOOT_SAFE, f, -3.3f, -3.0f, 0);
    }
}
/* 12 x 8 m */
static void shop_rooms(builder *b, place f) {
    for (int i = 0; i < 3; i++) for (int k = 0; k < 2; k++) if (chance(b, 0.8f)) inside(b, "shelf", f, -4.2f + (float)i * 2.6f, -2.2f + (float)k * 2.1f, chance(b, 0.2f) ? 0.5f : 0);
    inside(b, "desk", f, 4.2f, 1.2f, PI_F / 2); inside(b, "vending_machine", f, 5.2f, -3.3f, 0); if (chance(b, 0.5f)) inside(b, "vending_machine", f, 4.1f, -3.4f, 0);
    if (chance(b, 0.9f)) loot_inside(b, LOOT_KITCHEN, f, -5.2f, -3.3f, 0);
    if (chance(b, 0.7f)) loot_inside(b, LOOT_CRATE, f, 2.7f, -3.3f, 0);
    if (chance(b, 0.4f)) loot_inside(b, LOOT_SAFE, f, 5.3f, 2.9f, -PI_F / 2);
}
/* 10 x 10 m */
static void bunker_rooms(builder *b, place f) {
    for (int i = 0; i < 3; i++) if (chance(b, 0.85f)) inside(b, "bed", f, -4.3f, -3.4f + (float)i * 2.6f, 0);
    inside(b, "locker", f, -2.6f, -4.6f, 0); inside(b, "locker", f, -1.6f, -4.6f, 0); inside(b, "console_panel", f, 1.6f, -4.3f, 0); inside(b, "server_rack", f, 3.2f, -4.3f, 0);
    inside(b, "table", f, 2.4f, 0.4f, 0.2f); inside(b, "chair", f, 1.1f, 0.3f, 1.4f); inside(b, "shelf", f, 4.65f, -1.6f, PI_F / 2);
    loot_inside(b, LOOT_ARMS, f, -0.4f, -4.4f, 0); loot_inside(b, LOOT_ARMS, f, 4.3f, 1.6f, -PI_F / 2);
    if (chance(b, 0.7f)) loot_inside(b, LOOT_SAFE, f, 4.4f, -4.4f, -PI_F / 4);
    if (chance(b, 0.6f)) loot_inside(b, LOOT_MEDICAL, f, 4.4f, 3.6f, -PI_F / 2);
    if (chance(b, 0.6f)) loot_inside(b, LOOT_KITCHEN, f, -4.3f, 4.2f, PI_F / 2);
}
/* 20 x 14 m */
static void factory_rooms(builder *b, place f) {
    inside(b, "conveyor", f, -5, -3.0f, 0); inside(b, "conveyor", f, -5, 0.0f, 0); inside(b, "conveyor", f, -5, 3.0f, 0);
    inside(b, "crusher", f, -5, -5.6f, 0); inside(b, "machine_shop", f, 0.4f, -6.2f, 0); inside(b, "machine_shop", f, 3.6f, -6.2f, 0); inside(b, "pipe_large", f, 8.9f, -2.6f, 0);
    if (chance(b, 0.6f)) inside(b, "workbench_metal", f, 5, 1.4f, 0.1f);
    for (int i = 0; i < 3; i++) if (chance(b, 0.8f)) inside(b, "shelf", f, -9.65f, -4.5f + (float)i * 2, PI_F / 2);
    inside(b, "desk", f, 7.6f, 5.6f, 0); if (chance(b, 0.5f)) inside(b, "rubble_pile", f, 1.4f, 0.4f, 0.8f);
    loot_inside(b, LOOT_TOOLS, f, -8.8f, -6.3f, 0); loot_inside(b, LOOT_TOOLS, f, 6.2f, -6.3f, 0); loot_inside(b, LOOT_FUEL, f, 7.6f, 1.7f, 0);
    if (chance(b, 0.8f)) loot_inside(b, LOOT_CRATE, f, -8.9f, 3.4f, PI_F / 2);
    if (chance(b, 0.5f)) loot_inside(b, LOOT_TECH, f, 9.3f, 3.3f, -PI_F / 2);
    if (chance(b, 0.4f)) loot_inside(b, LOOT_SAFE, f, 9.3f, 6.2f, -PI_F / 2);
}
/* 16 x 12 m */
static void hospital_rooms(builder *b, place f) {
    for (int i = 0; i < 4; i++) { if (chance(b, 0.85f)) inside(b, "hospital_bed", f, -7.1f + (float)i * 2.3f, -4.6f, 0); if (i < 2 && chance(b, 0.7f)) inside(b, "hospital_bed", f, -7.1f + (float)i * 2.3f, -0.6f, 0); }
    inside(b, "desk", f, 3.4f, 1.6f, 0); inside(b, "chair", f, 3.4f, 0.7f, 0.2f); inside(b, "shelf", f, 7.65f, -2.5f, PI_F / 2); inside(b, "shelf", f, 7.65f, -0.8f, PI_F / 2); inside(b, "locker", f, 2.4f, -5.6f, 0);
    loot_inside(b, LOOT_MEDICAL, f, 5.4f, -5.5f, 0); loot_inside(b, LOOT_MEDICAL, f, 3.6f, -5.5f, 0); loot_inside(b, LOOT_MEDICAL, f, -7.4f, 2.4f, PI_F / 2);
    if (chance(b, 0.7f)) loot_inside(b, LOOT_MEDICAL, f, 7.4f, 1.6f, -PI_F / 2);
    if (chance(b, 0.5f)) loot_inside(b, LOOT_HOME, f, 7.4f, 5.0f, -PI_F / 2);
    if (chance(b, 0.6f)) loot_inside(b, LOOT_BODY, f, -2.6f, 1.6f, 0.8f);
}
/* 18 x 18 m */
static void station_rooms(builder *b, place f) {
    for (int row = 0; row < 2; row++) for (int i = 0; i < 5; i++) { inside(b, "server_rack", f, -7.6f + (float)i * 0.95f, -6.8f + (float)row * 2.6f, 0); inside(b, "server_rack", f, 3.6f + (float)i * 0.95f, -6.8f + (float)row * 2.6f, 0); }
    for (int i = 0; i < 3; i++) inside(b, "console_panel", f, -2.2f + (float)i * 2.2f, -1.4f, 0);
    inside(b, "desk", f, -6.8f, 1.6f, PI_F / 2); inside(b, "chair", f, -5.7f, 1.6f, -PI_F / 2); inside(b, "desk", f, 6.8f, 1.6f, PI_F / 2); inside(b, "chair", f, 5.7f, 1.6f, PI_F / 2);
    inside(b, "table", f, -4.6f, 5.4f, 0); inside(b, "shelf", f, -8.65f, 5, PI_F / 2); inside(b, "locker", f, 8.6f, 5, -PI_F / 2); inside(b, "locker", f, 8.6f, 6, -PI_F / 2);
    loot_inside(b, LOOT_CLIMATE, f, 0, -8.3f, 0); loot_inside(b, LOOT_CLIMATE, f, -8.3f, -8.3f, 0); loot_inside(b, LOOT_CLIMATE, f, 8.3f, -8.3f, 0);
    loot_inside(b, LOOT_TECH, f, -8.4f, 3.2f, PI_F / 2); loot_inside(b, LOOT_TECH, f, 8.4f, -1.6f, -PI_F / 2); loot_inside(b, LOOT_ARMS, f, 8.4f, 7.6f, -PI_F / 2); loot_inside(b, LOOT_MEDICAL, f, -8.4f, 7.8f, PI_F / 2);
}
typedef struct building { const char *id; void (*rooms)(builder *b, place f); } building;
static const building HOUSE = { "house_ruin", house_rooms }, SHOP = { "shop_ruin", shop_rooms }, BUNKER = { "bunker_shell", bunker_rooms }, FACTORY = { "factory_hall", factory_rooms },
                      HOSPITAL = { "hospital_block", hospital_rooms }, STATION = { "climate_station_hall", station_rooms }, FLATS = { "apartment_block", 0 };
static int build(builder *b, const building *k, place f, float x, float z, float yaw) {
    place at = in(f, x, 0, z, yaw); float hx, hz, low = 1e9f, high = -1e9f;
    const int m = content_find_model(b->c, k->id);
    if (m < 0) return 0;
    reach_of(b->c->models + m, b->c, &hx, &hz);
    for (int j = -3; j <= 3; j++) for (int i = -3; i <= 3; i++) {
        const vec3 q = in(at, hx * (float)i / 3, 0, hz * (float)j / 3, 0).pos; const float h = ground_at(b, q.x, q.z);
        low = minf(low, h); high = maxf(high, h);
    }
    const vec3 sill = in(at, 0, 0, hz + 0.6f, 0).pos;
    at.pos.y = high + 0.06f;                            /* the floor clears the ground, the sill stays a step */
    if (high - low > 0.34f || at.pos.y - ground_at(b, sill.x, sill.z) > 0.3f) return 0;
    if (!put(b, k->id, at, 1.4f, 0)) return 0;
    if (k->rooms) k->rooms(b, at);
    return 1;
}

/* The building a site is about. When a second road runs through its usual place it moves around the site. */
static void build_main(builder *b, const building *k, place f, float x, float z, float yaw) {
    if (build(b, k, f, x, z, yaw)) return;
    for (int ring = 0; ring < 3; ring++) for (int i = 0; i < 24; i++) {
        const float a = PI_F + (float)i * PI_F / 12, d = sqrtf(x * x + z * z) * (1 + 0.2f * (float)ring);
        if (build(b, k, f, d * sinf(a), d * cosf(a), a + PI_F)) return;       /* the door faces the middle */
    }
}

static void stand_main(builder *b, const char *id, place f, float x, float z, float yaw) {
    for (int i = 0; i < 24; i++) if (stand(b, id, f, (i & 1 ? -x : x) * (1 + 0.1f * (float)(i / 4)), (i & 2 ? -z : z) * (1 + 0.15f * (float)(i / 4)), yaw + (float)(i / 4), 0)) return;
}

/* ---- sites. `f` is the POI: its main street runs along local z and leaves at +z ---- */
/* Pieces of wall where a building once stood. */
static void foundations(builder *b, place f, float x, float z, float yaw) {
    place at = in(f, x, 0, z, yaw);
    if (!stand(b, "ruin_floor", at, 0, 0, 0, 0)) return;
    const solid slab = b->solids[--b->solid_count];     /* out of the way while its walls go up */
    if (chance(b, 0.8f)) stand(b, chance(b, 0.5f) ? "ruin_wall" : "ruin_wall_broken", at, -0.9f, -2.8f, 0, 0);
    if (chance(b, 0.6f)) stand(b, "ruin_wall_broken", at, -2.8f, 0.6f, PI_F / 2, 0);
    if (chance(b, 0.6f)) stand(b, "ruin_pillar", at, 2.6f, 2.6f, 0, 0);
    if (chance(b, 0.6f)) stand(b, "rubble_pile", at, -0.4f, 0.8f, some(b, 0.4f), 0);
    at.pos.y = ground_at(b, at.pos.x, at.pos.z) + 0.26f;
    if (chance(b, 0.3f)) {
        place spot = in(at, 2.4f, 0, -1.3f, PI_F / 2);
        spot.pos.y = maxf(spot.pos.y, ground_at(b, spot.pos.x, spot.pos.z));
        loot_at(b, LOOT_HOME, spot);
    }
    if (b->solid_count < MAX_SOLIDS) b->solids[b->solid_count++] = slab;
}
static void litter(builder *b, place f, float radius, int count) {
    static const char *const things[] = { "rubble_pile", "rubble_pile", "concrete_barrier", "ruin_wall_broken", "car_wreck", "sign_post" };
    for (int i = 0; i < count; i++) {
        const float a = rng_range(&b->r, 0, 2 * PI_F), d = radius * sqrtf(rng_f(&b->r)) * 0.93f;
        stand(b, things[rng_below(&b->r, COUNT(things))], f, d * cosf(a), d * sinf(a), some(b, PI_F), 0);
    }
}
static void lamps(builder *b, place f, float from, float to, float gap, float side) {
    int left = 0;
    for (float z = from; z <= to; z += gap, left ^= 1) if (chance(b, 0.8f)) stand(b, "street_lamp", f, left ? -side : side, z, left ? 0 : PI_F, 0);
}
static void fence_ring(builder *b, place f, const char *id, float radius, float gap, float keep) {
    const int n = (int)(2 * PI_F * radius / gap);
    for (int i = 0; i < n; i++) {
        const float a = (float)i * 2 * PI_F / (float)n;
        if (fabsf(sinf(a / 2)) < 0.16f || !chance(b, keep)) continue;         /* the gate faces the road at +z */
        stand(b, id, f, radius * sinf(a), radius * cosf(a), a, 0);
    }
}

static void start_site(builder *b, place f) {
    stand(b, "tent", f, -10, -6, 0.8f, 0); stand(b, "campfire_old", f, -7.2f, -0.6f, 0, 0); stand(b, "tent", f, -11.5f, 3, 1.5f, 0);
    stand(b, "sign_post", f, 6.4f, 14, 0, 0); stand(b, "street_lamp", f, 6.2f, 22, PI_F, 0); stand(b, "sandbags", f, -7.5f, 8, 0.3f, 0); stand(b, "rubble_pile", f, 16, 10, 0.5f, 0); stand(b, "truck_wreck", f, 9, -8, 2.6f, 0); stand(b, "ruin_wall_broken", f, 12, 6, 1.2f, 0);
    loot_outside(b, LOOT_CAMP, f, -7.2f, -9.4f, 0.4f); loot_outside(b, LOOT_TOOLS, f, 7.2f, -3.8f, 0.7f); loot_outside(b, LOOT_MEDICAL, f, -8.6f, 0.9f, 1.2f); loot_outside(b, LOOT_CRATE, f, 11, 3, 0.4f);
    litter(b, f, 32, 7);
}
static void station_site(builder *b, place f) {
    build_main(b, &STATION, f, 0, -26, 0); build(b, &BUNKER, f, -32, 6, PI_F / 2); build(b, &HOUSE, f, 30, 12, -PI_F / 2);
    stand(b, "antenna_dish", f, 22, -30, 0.5f, 0); stand(b, "antenna_dish", f, 30, -22, 0.9f, 0); stand(b, "antenna_dish", f, -24, -34, -0.4f, 0); stand(b, "radio_tower", f, 38, -8, 0, 0);
    stand(b, "storage_tank", f, -22, -14, 0, 0); stand(b, "storage_tank", f, -29, -16, 0, 0); stand(b, "pipe_large", f, -25, -8.6f, PI_F / 2, 0);
    stand(b, "shipping_container", f, 14, 20, 0.1f, 0); stand(b, "shipping_container", f, 17.4f, 20.6f, 0.12f, 0); stand(b, "truck_wreck", f, 9, 6, 0.5f, 0); stand(b, "helicopter_wreck", f, -14, 28, 0.9f, 0);
    for (int i = 0; i < 4; i++) { stand(b, "concrete_barrier", f, -6.5f - (float)i * 2.3f, 44, 0, 0); stand(b, "concrete_barrier", f, 6.5f + (float)i * 2.3f, 44, 0, 0); }
    stand(b, "sandbags", f, -7, 40, 0, 0); stand(b, "sandbags", f, 7, 40, 0, 0);
    lamps(b, f, -8, 48, 14, 6); fence_ring(b, f, "fence_concrete", 55, 3.1f, 0.75f); litter(b, f, 50, 8);
    loot_outside(b, LOOT_ARMS, f, 9, 38, 0); loot_outside(b, LOOT_TECH, f, 20, -24, 0); loot_outside(b, LOOT_CRATE, f, 14.6f, 25, 0); loot_outside(b, LOOT_BODY, f, -5, 31, 1);
}
/* Two rows of buildings along the street and a second line behind them. */
static void block_site(builder *b, place f) {
    const float r = b->site->radius;
    for (int side = -1; side <= 1; side += 2) for (float z = -r + 14; z < r - 10;) {
        const float pick = rng_f(&b->r), yaw = side > 0 ? -PI_F / 2 : PI_F / 2, s = (float)side; float width = 10;
        if (pick < 0.27f) { build(b, &FLATS, f, s * 14.5f, z + 5, yaw); width = 19; }
        else if (pick < 0.62f) { build(b, &HOUSE, f, s * (11 + some(b, 1)), z, yaw + some(b, 0.05f)); width = 11; }
        else if (pick < 0.82f) { build(b, &SHOP, f, s * 10.5f, z + 2, yaw); width = 15; }
        else { foundations(b, f, s * 11, z, yaw); width = 9.5f; }
        z += width + rng_range(&b->r, 0.5f, 4);
    }
    for (int side = -1; side <= 1; side += 2) for (float z = -r + 26; z < r - 22; z += rng_range(&b->r, 15, 22)) {
        const float s = (float)side, x = s * rng_range(&b->r, 34, 42), yaw = side > 0 ? -PI_F / 2 : PI_F / 2;
        if (chance(b, 0.3f)) build(b, &FLATS, f, x + s * 3, z, yaw);
        else if (chance(b, 0.6f)) build(b, &HOUSE, f, x, z, yaw + some(b, 0.3f));
        else foundations(b, f, x, z, yaw + some(b, 0.4f));
        if (chance(b, 0.5f)) { stand(b, "fence_wood", f, x - s * 9, z - 3, PI_F / 2, 0); stand(b, "fence_wood", f, x - s * 9, z, PI_F / 2, 0); }
        if (chance(b, 0.4f)) build(b, &HOUSE, f, x + s * 19, z + some(b, 4), yaw);
    }
    lamps(b, f, -r + 8, r - 6, 17, 5.6f);
    for (float z = -r + 12; z < r - 8; z += rng_range(&b->r, 9, 20)) {        /* what the flood left in the street */
        static const char *const wrecks[] = { "car_wreck", "car_wreck", "car_wreck", "bus_wreck", "truck_wreck", "rubble_pile" };
        stand(b, wrecks[rng_below(&b->r, COUNT(wrecks))], f, some(b, 1.6f) + (chance(b, 0.5f) ? 1.6f : -1.6f), z, some(b, 0.35f) + (chance(b, 0.5f) ? PI_F : 0), 1);
    }
    if (chance(b, 0.5f)) stand(b, "billboard", f, 24, 8, -0.7f, 0);
    litter(b, f, r, 26);
    for (int i = 0; i < 5; i++) loot_outside(b, (theme)(i == 0 ? LOOT_BODY : i < 3 ? LOOT_CRATE : LOOT_FUEL), f, some(b, 26), some(b, r * 0.8f), some(b, 3));
}
static void gas_site(builder *b, place f) {
    build_main(b, &SHOP, f, -17, -6, PI_F / 2);
    for (int i = 0; i < 3; i++) stand(b, "fuel_pump", f, -7, -8 + (float)i * 4.5f, 0, 0);
    stand(b, "billboard", f, 10, 22, -0.4f, 0); stand(b, "sign_post", f, 5, 26, 0, 0); stand(b, "storage_tank", f, 16, -20, 0, 0); stand(b, "bus_wreck", f, 11, -4, 0.3f, 0);
    stand(b, "car_wreck", f, -7.5f, 9, 0.7f, 0); stand(b, "car_wreck", f, 9, 11, 2.2f, 0); stand(b, "truck_wreck", f, -14, -22, 1.2f, 0); if (chance(b, 0.6f)) build(b, &HOUSE, f, 21, 7, -PI_F / 2);
    for (int i = 0; i < 4; i++) stand(b, "barrel_oil", f, -25 + (float)i * 0.9f, 5 + some(b, 0.7f), 0, 0);
    lamps(b, f, -20, 26, 15, 5.8f); litter(b, f, 34, 7);
    loot_outside(b, LOOT_FUEL, f, -10, -13, 0); loot_outside(b, LOOT_FUEL, f, 13, -15, 0); loot_outside(b, LOOT_TOOLS, f, -8, 13.5f, 0.6f); loot_outside(b, LOOT_CRATE, f, 14, -11, 0.4f);
}
static void bunker_site(builder *b, place f) {
    build_main(b, &BUNKER, f, 0, -16, 0); build(b, &BUNKER, f, -21, 2, PI_F / 2);
    stand(b, "shipping_container", f, 15, -8, 0.1f, 0); stand(b, "shipping_container", f, 18.5f, -7.6f, 0.1f, 0); stand(b, "truck_wreck", f, 11, 9, 0.4f, 0); stand(b, "antenna_dish", f, 13, -22, 0.6f, 0);
    for (int i = 0; i < 3; i++) { stand(b, "sandbags", f, -6 - (float)i * 2.5f, 20, 0, 0); stand(b, "sandbags", f, 6 + (float)i * 2.5f, 20, 0, 0); stand(b, "concrete_barrier", f, -6 - (float)i * 2.2f, 30, 0.1f, 0); stand(b, "concrete_barrier", f, 6 + (float)i * 2.2f, 30, -0.1f, 0); }
    stand(b, "tent", f, 22, 9, -0.6f, 0); fence_ring(b, f, "fence_scrap", 37, 3.1f, 0.7f); litter(b, f, 34, 5);
    loot_outside(b, LOOT_ARMS, f, 8, 17.5f, 0); loot_outside(b, LOOT_ARMS, f, 15.2f, -3.4f, 0); loot_outside(b, LOOT_BODY, f, -8, 23, 1.2f); loot_outside(b, LOOT_CRATE, f, 19, 13, 0.8f);
}
static void factory_site(builder *b, place f) {
    build_main(b, &FACTORY, f, -19, -14, PI_F / 2); build(b, &FACTORY, f, 21, -26, -PI_F / 2); build(b, &SHOP, f, 14, 14, -PI_F / 2);
    for (int i = 0; i < 3; i++) stand(b, "storage_tank", f, -38 + (float)i * 6.2f, 14, 0, 0);
    for (int i = 0; i < 4; i++) stand(b, "pipe_large", f, -38 + (float)i * 6.1f, 19.4f, PI_F / 2, 0);
    for (int i = 0; i < 8; i++) if (chance(b, 0.8f)) stand(b, "shipping_container", f, 27 + (float)(i % 4) * 3.4f, 9 + (float)(i / 4) * 8, some(b, 0.06f), 0);
    stand(b, "truck_wreck", f, 7.5f, 30, 0.2f, 0); stand(b, "truck_wreck", f, -8, 27, 2.9f, 0); stand(b, "bus_wreck", f, -10, 44, 0.3f, 0); stand(b, "crusher", f, -16, 27, 0.4f, 0);
    lamps(b, f, -40, 50, 18, 5.6f); fence_ring(b, f, "fence_scrap", 56, 3.1f, 0.6f); litter(b, f, 52, 16);
    loot_outside(b, LOOT_TOOLS, f, -12, 30, 0); loot_outside(b, LOOT_FUEL, f, -30, 23, 0); loot_outside(b, LOOT_CRATE, f, 25, 18, 0); loot_outside(b, LOOT_CRATE, f, 32, 27, 0); loot_outside(b, LOOT_TOOLS, f, 8, -10, 0);
}
static void tower_site(builder *b, place f) {
    stand_main(b, "radio_tower", f, -8, -12, 0); build(b, &HOUSE, f, 13, -6, -PI_F / 2); stand(b, "antenna_dish", f, -17, -4, 0.8f, 0); stand(b, "antenna_dish", f, -17, 4, 1.3f, 0);
    stand(b, "shipping_container", f, 10, 9, PI_F / 2, 0); stand(b, "generator", f, -10, -7, 0, 0); stand(b, "switch_box", f, -7, -9.6f, 0, 0);
    fence_ring(b, f, "fence_scrap", 28, 3.1f, 0.75f); litter(b, f, 26, 3);
    loot_outside(b, LOOT_TECH, f, -11, -11, 0.4f); loot_outside(b, LOOT_TECH, f, -14.6f, 1, 1); loot_outside(b, LOOT_CRATE, f, 8, 12.5f, 0);
}
static void hospital_site(builder *b, place f) {
    build_main(b, &HOSPITAL, f, -17, -10, PI_F / 2); build(b, &HOSPITAL, f, 18, -20, -PI_F / 2); build(b, &HOUSE, f, 13, 6, -PI_F / 2);
    for (int i = 0; i < 3; i++) stand(b, "tent", f, -12 - (float)i * 4.2f, 14, 0, 0);
    stand(b, "truck_wreck", f, -7.6f, 3, 0.1f, 0); stand(b, "truck_wreck", f, 7.5f, 22, 0.3f, 0); stand(b, "bus_wreck", f, 12, 32, 0.8f, 0);
    for (int i = 0; i < 4; i++) stand(b, "concrete_barrier", f, (i & 1 ? 1.f : -1.f) * (6 + (float)(i / 2) * 2.3f), 40, 0, 0);
    lamps(b, f, -34, 42, 16, 5.6f); litter(b, f, 46, 12);
    loot_outside(b, LOOT_MEDICAL, f, -12, 18, 0); loot_outside(b, LOOT_BODY, f, -16, 18, 0.3f); loot_outside(b, LOOT_BODY, f, -18, 18.4f, -0.2f); loot_outside(b, LOOT_MEDICAL, f, -20.4f, 18, 0); loot_outside(b, LOOT_CRATE, f, 9, 27, 0.4f);
}
static void crash_site(builder *b, place f) {
    stand_main(b, "helicopter_wreck", f, -10, -4, 0.7f); if (chance(b, 0.5f)) stand(b, "helicopter_wreck", f, 15, 14, 2.4f, 0);
    for (int i = 0; i < 4; i++) stand(b, "turbine_blade", f, some(b, 26), some(b, 26), some(b, PI_F), 0);
    for (int i = 0; i < 6; i++) stand(b, "rubble_pile", f, -10 + some(b, 14), -4 + some(b, 14), some(b, PI_F), 0);
    stand(b, "shipping_container", f, 9, -13, 0.5f, 0); stand(b, "tent", f, 13, 2, -1.2f, 0); stand(b, "sandbags", f, 10, 6, 0.4f, 0); stand(b, "campfire_old", f, 9, 1.5f, 0, 0);
    loot_outside(b, LOOT_ARMS, f, -7, -9, 0.3f); loot_outside(b, LOOT_ARMS, f, -14, 2, 1); loot_outside(b, LOOT_BODY, f, -6, 1, 0.9f); loot_outside(b, LOOT_BODY, f, -13, -9, 2); loot_outside(b, LOOT_TECH, f, 7, -8, 0); loot_outside(b, LOOT_CRATE, f, 14, -2, 0.4f);
    litter(b, f, 42, 6);
}
static void camp_site(builder *b, place f) {
    const place c = in(f, -11, 0, -3, 0);                /* beside the road */
    stand(b, "campfire_old", c, 0, 0, 0, 0); stand_main(b, "tent", f, -10, -11, 0.5f);
    for (int i = 1; i < 5; i++) { const float a = 0.6f + (float)i * 1.18f; if (chance(b, 0.8f)) stand(b, "tent", c, 7.2f * sinf(a), 7.2f * cosf(a), a, 0); }
    stand(b, "chair", c, 1.6f, 0.8f, 1, 0); stand(b, "chair", c, -1.2f, 1.5f, -0.6f, 0); stand(b, "workbench", f, 10, -6, -1.2f, 0); stand(b, "car_wreck", f, 11, 3, 0.4f, 0); stand(b, "shipping_container", f, 13, -14, 0.8f, 0);
    for (int i = 0; i < 2; i++) { stand(b, "sandbags", f, -6 - (float)i * 2.5f, 21, 0, 0); stand(b, "sandbags", f, 6 + (float)i * 2.5f, 21, 0, 0); }
    fence_ring(b, f, "fence_wood", 27, 3.1f, 0.6f);
    loot_outside(b, LOOT_CAMP, c, 3.4f, -2.6f, 0.4f); loot_outside(b, LOOT_CAMP, f, 10, -9, 0.2f); loot_outside(b, LOOT_KITCHEN, c, -2.8f, -2.2f, 1); if (chance(b, 0.5f)) loot_outside(b, LOOT_ARMS, f, 9.4f, -13, 0.8f);
}

/* Wrecks, lamps and signs along the roads between the sites. */
static void roadside(builder *b) {
    for (int r = 0; r < b->plan->road_count; r++) {
        const path_point *v = b->plan->points + b->plan->roads[r].first; float next = rng_range(&b->r, 40, 90), at = 0;
        for (int i = 0; i + 1 < b->plan->roads[r].count; i++) {
            const float dx = v[i + 1].x - v[i].x, dz = v[i + 1].z - v[i].z, l = sqrtf(dx * dx + dz * dz);
            if (l < 0.1f) continue;
            for (; next < at + l; next += rng_range(&b->r, 45, 130)) {
                const float f = (next - at) / l; const vec3 p = v3(lerpf(v[i].x, v[i + 1].x, f), 0, lerpf(v[i].z, v[i + 1].z, f));
                int near = 0; for (int k = 0; k < b->plan->poi_count; k++) near |= hypotf(p.x - b->plan->pois[k].pos.x, p.z - b->plan->pois[k].pos.z) < b->plan->pois[k].radius + 6;
                if (near) continue;
                const place here = { p, atan2f(dx, dz) }; const float side = chance(b, 0.5f) ? 1 : -1, pick = rng_f(&b->r);
                b->solid_count = 0;
                if (terrain_height(b->t, p.x, p.z) < -0.6f) continue;
                if (pick < 0.3f) stand(b, "car_wreck", here, side * 1.9f, 0, some(b, 0.5f), 1);
                else if (pick < 0.36f) stand(b, "truck_wreck", here, side * 2, 0, some(b, 0.3f), 1);
                else if (pick < 0.40f) stand(b, "bus_wreck", here, side * 1.8f, 0, some(b, 0.3f), 1);
                else if (pick < 0.62f) stand(b, "street_lamp", here, side * 5, 0, 0, 0);
                else if (pick < 0.74f) stand(b, "sign_post", here, side * 5, 0, some(b, 0.2f), 0);
                else if (pick < 0.84f) for (int k = -1; k <= 1; k++) stand(b, "concrete_barrier", here, (float)k * 2.3f, 0, some(b, 0.15f), 1);
                else if (pick < 0.90f) stand(b, "billboard", here, side * 9, 0, some(b, 0.3f), 0);
                else stand(b, "rubble_pile", here, side * 5.6f, 0, some(b, 3), 0);
                if (pick < 0.4f && chance(b, 0.3f)) loot_outside(b, chance(b, 0.5f) ? LOOT_BODY : LOOT_CRATE, here, -side * 3, 2, some(b, 2));
            }
            at += l;
        }
    }
}
static void boulder(builder *b, place at, float scale) {
    const int m = content_find_model(b->c, "boulder"), before = b->out->prop_count;
    if (m < 0) return;
    float hx, hz, height; vec3 up; reach_of(b->c->models + m, b->c, &hx, &hz);
    ground_plane(b->t, at, hx * scale * 0.85f, hz * scale * 0.85f, &height, &up);
    up = lean_at_most(up, ROCK_STEEPEST);
    at.pos.y = seat_height(b->t, at, up, hx * scale, hz * scale) - 0.3f * scale;     /* round below */
    prop_at(b, "boulder", at, scale);
    if (b->out->prop_count > before) b->out->props[before].up = up;
}
/* Boulders too big to mine, on broken ground. Drowned ruins between the blocks of the city. */
static void landmarks(builder *b) {
    b->solid_count = 0;
    for (int i = 0; i < 9000; i++) {
        const float x = rng_range(&b->r, -1960, 1960), z = rng_range(&b->r, -1960, 1960), k = rng_f(&b->r), spin = some(b, PI_F);
        const biome w = terrain_biome(b->t, x, z); const vec3 n = terrain_normal(b->t, x, z); const float h = terrain_height(b->t, x, z);
        const place at = { v3(x, 0, z), spin };
        b->solid_count = 0;
        const solid s = { x, z, 4, 4, 0, 1 };
        if (h < -2 || on_mask(b, &s, MASK_ROAD | MASK_BUILT)) continue;
        if (w == BIOME_COAST) {
            if (n.y > 0.985f && k < 0.5f && noise2(x / 160, z / 160, (u32)b->t->seed) > -0.1f) foundations(b, at, 0, 0, 0);
            else if (k < 0.65f) stand(b, k < 0.55f ? "rubble_pile" : "ruin_pillar", at, 0, 0, 0, 0);
        } else if (k < (w == BIOME_HIGHLAND ? 0.10f : w == BIOME_DESERT || w == BIOME_SAVANNA ? 0.09f : 0.02f) * (n.y < 0.93f ? 2.f : 1.f) && n.y > 0.7f && h > 1) {
            const float scale = rng_range(&b->r, 0.6f, 1.9f);
            mark(b, &(solid){ x, z, 2.2f * scale, 2 * scale, sinf(spin), cosf(spin) }, 1.2f, MASK_BUILT);
            boulder(b, (place){ v3(x, h, z), spin }, scale);
        }
    }
}

/* The `up` whose lean turns the direction `from` onto `to` */
static vec3 lean_onto(vec3 from, vec3 to) {
    const float dx = to.x - from.x, dz = to.z - from.z, l = sqrtf(dx * dx + dz * dz);
    if (l < 1e-4f) return v3(0, 1, 0);
    const vec3 axis = v3(dz / l, 0, -dx / l), a = v3_mad(from, axis, -v3_dot(from, axis)), c = v3_mad(to, axis, -v3_dot(to, axis));
    const float angle = atan2f(v3_dot(axis, v3_cross(a, c)), v3_dot(a, c));
    return v3(dx / l * sinf(angle), cosf(angle), dz / l * sinf(angle));
}
/* Outcrops on steep ground. Come last and keep off everything else, so nothing moves in regions that are already played. */
static void outcrops(builder *b) {
    static const struct { const char *id; float hx, hz, tall; } kinds[] = { { "outcrop_a", 4, 2.2f, 4.6f }, { "outcrop_b", 9.5f, 3.2f, 7 }, { "outcrop_c", 2.4f, 1.8f, 3.5f } };
    world_layout *o = b->out;
    rng r = rng_seed(b->t->seed ^ 0x0c70b5ull);
    for (int i = 0; i < 14000; i++) {
        const float x = rng_range(&r, -1900, 1900), z = rng_range(&r, -1900, 1900), k = rng_f(&r), grow = rng_range(&r, 0.7f, 1.35f), turn = rng_range(&r, -0.5f, 0.5f);
        const biome w = terrain_biome(b->t, x, z); const vec3 n = terrain_normal(b->t, x, z); const float h = terrain_height(b->t, x, z);
        if (h < 2 || n.y > 0.93f || n.y < 0.6f || k > (w == BIOME_HIGHLAND ? 0.5f : w == BIOME_DESERT || w == BIOME_SAVANNA ? 0.6f : 0.35f)) continue;
        const int kind = rng_f(&r) < 0.45f ? 2 : rng_f(&r) < 0.7f ? 0 : 1;
        const float yaw = atan2f(n.x, n.z) + turn, hx = kinds[kind].hx * grow, hz = kinds[kind].hz * grow;     /* the face looks downhill */
        const solid s = { x, z, hx, hz, sinf(yaw), cosf(yaw) };
        if (on_mask(b, &s, MASK_ROAD | MASK_BUILT | MASK_THING)) continue;
        float foot = h;                                        /* sits on its lowest corner, so no edge hangs in the air */
        for (int j = 0; j < 4; j++) { const vec3 c = yaw_rotate(v3(j & 1 ? hx : -hx, 0, j & 2 ? hz : -hz), yaw); foot = minf(foot, terrain_height(b->t, x + c.x * 0.8f, z + c.z * 0.8f)); }
        if (h - foot > minf(kinds[kind].tall * grow * 0.45f, 2.6f)) continue;
        int free_ = 1;
        for (int j = 0; j < o->node_count && free_; j++) free_ = fabsf(o->nodes[j].pos.x - x) > hx + 2.5f || fabsf(o->nodes[j].pos.z - z) > hx + 2.5f;
        for (int j = 0; j < o->loot_count && free_; j++) free_ = fabsf(o->loot[j].pos.x - x) > hx + 3 || fabsf(o->loot[j].pos.z - z) > hx + 3;
        if (!free_) continue;
        mark(b, &s, 1.5f, MASK_BUILT);
        /* Scans of a rock face and nothing behind it, open along a plane that rises at 55 degrees from its foot: leant back
         * until that lies on the slope, as far as things lean, and dug in until its foot is in the ground */
        place at = { v3(x, h, z), yaw }; float height; vec3 plane;
        ground_plane(b->t, at, hx * 0.8f, hz * 0.8f, &height, &plane);
        const vec3 up = lean_at_most(lean_onto(yaw_rotate(v3(0, 0.574f, 0.819f), yaw), plane), LIE_STEEPEST);
        at.pos.y = seat_height(b->t, at, up, hx, hz) - 0.2f;
        const int before = o->prop_count;
        prop_at(b, kinds[kind].id, at, grow);
        if (o->prop_count > before) o->props[before].up = up;
    }
}

/* ---- nature ---- */
enum { SCATTER_CELL = 8, SCATTER_N = 4096 / SCATTER_CELL, PATCH_CELL = 4, PATCH_N = SCATTER_N / PATCH_CELL + 1 };
typedef struct species { u16 type; float density[BIOME_COUNT]; float min_y, room; const node_def *n; } species;

/* How thick each species grows around here: 0..3, mean 1. Trees form woods, ore comes in fields. */
static float *patches(const species *list, int count, u32 seed) {
    float *v = malloc(sizeof(float) * (size_t)count * PATCH_N * PATCH_N);
    if (!v) die("populate: out of memory");
    for (int i = 0; i < count; i++) {
        const node_def *n = list[i].n; const int tree = !n->pickup && n->tool == TOOL_CHOP, ore = n->tool == TOOL_MINE;
        /* All trees share their woods, so forests are mixed and leave clearings. */
        const u32 s = tree ? seed : seed + 101 + (u32)list[i].type * 7; const float size = tree ? 170.f : ore ? 210.f : 90.f, low = tree ? 0.15f : ore ? 0.02f : 0.25f, edge = tree ? -0.05f : ore ? 0.12f : -0.05f;
        float *p = v + i * PATCH_N * PATCH_N; double sum = 0;
        for (int z = 0; z < PATCH_N; z++) for (int x = 0; x < PATCH_N; x++) {
            const float fx = (float)(x * PATCH_CELL * SCATTER_CELL), fz = (float)(z * PATCH_CELL * SCATTER_CELL);
            const float f = noise2(fx / size, fz / size, s) + 0.35f * noise2(fx / size * 2.7f, fz / size * 2.7f, s + 1);
            sum += p[z * PATCH_N + x] = low + smoothf(edge, edge + 0.35f, f) * (tree ? 0.7f + 0.6f * noise2(fx / 300, fz / 300, seed + 900 + (u32)list[i].type) : 1);
        }
        const float scale = (float)(PATCH_N * PATCH_N / sum);
        for (int k = 0; k < PATCH_N * PATCH_N; k++) p[k] = maxf(p[k] * scale, 0);
    }
    return v;
}
/* Its height from the ground it stands on. The place comes from the dice and stays: saves know their nodes by it */
static void seat_node(const builder *b, node_spawn *n) {
    const node_def *d = b->c->nodes + n->type; float hx = 0.3f, hz = 0.3f;
    const model_def *m = d->model < b->c->model_count ? b->c->models + d->model : 0;
    if (m) reach_of(m, b->c, &hx, &hz);
    const place at = { n->pos, n->yaw };
    if (m && (m->box_count || m->lies)) n->pos.y = seat_height(b->t, at, node_up(b->t, n, b->c), hx * n->scale, hz * n->scale) - (d->tool == TOOL_MINE ? 0.12f * n->scale : 0);
    else n->pos.y -= (1 - terrain_normal(b->t, n->pos.x, n->pos.z).y) * 0.24f;
}
static int scatter(builder *b, const species *list, int count, const float *thick, float scale, int limit) {
    world_layout *o = b->out; const terrain *t = b->t;
    const vec3 home = b->plan->pois[0].pos; int n = 0;
    rng r = rng_seed(t->seed ^ 0x5ca77e4ull);
    for (int cz = 0; cz < SCATTER_N; cz++) for (int cx = 0; cx < SCATTER_N; cx++) {
        const float x0 = (float)(cx * SCATTER_CELL) - WORLD_HALF, z0 = (float)(cz * SCATTER_CELL) - WORLD_HALF;
        const biome w = terrain_biome(t, x0 + 4, z0 + 4); const float low = terrain_height(t, x0 + 4, z0 + 4);
        if (low < -8 || mini(mini(cx, cz), mini(SCATTER_N - 1 - cx, SCATTER_N - 1 - cz)) < 13) continue;
        float sum[MAX_NODE_DEFS], total = 0;
        const int patch = cz / PATCH_CELL * PATCH_N + cx / PATCH_CELL;
        const float near = maxf(fabsf(x0 - home.x), fabsf(z0 - home.z)) < 190 ? 1.7f : 1;           /* a kind start: more to pick up */
        for (int i = 0; i < count; i++) total = sum[i] = total + list[i].density[w] * thick[i * PATCH_N * PATCH_N + patch] * (list[i].n->pickup ? near : 1);
        const float want = total * scale * (SCATTER_CELL * SCATTER_CELL / 10000.f);
        for (int k = (int)(want + rng_f(&r)); k > 0; k--) {
            const float x = x0 + SCATTER_CELL * rng_f(&r), z = z0 + SCATTER_CELL * rng_f(&r), pick = rng_f(&r) * total, spin = rng_f(&r) * 2 * PI_F, grow = rng_f(&r);
            int i = 0; while (i < count - 1 && sum[i] <= pick) i++;
            const species *s = list + i; const node_def *d = s->n; const float h = terrain_height(t, x, z);
            if (h < s->min_y || h > d->max_height) continue;
            const vec3 up = terrain_normal(t, x, z);
            if (up.y < cosf(d->max_slope * (PI_F / 180)) || !(d->grounds >> terrain_ground(t, x, z) & 1)) continue;
            u8 *m = mask_at(b, x, z);
            const solid spot = { x, z, s->room, s->room, 0, 1 };
            if (*m || on_mask(b, &spot, MASK_ROAD | MASK_BUILT)) continue;
            if (n < limit) {
                const float size = lerpf(d->min_scale, d->max_scale, grow);
                o->nodes[n] = (node_spawn){ s->type, v3(x, h, z), spin, size > 0 ? size : 1 };
                seat_node(b, o->nodes + n);
            }
            n++;
            if (s->room > 0.35f) *m |= MASK_THING;      /* nothing else grows in this square */
        }
    }
    return n;
}
static void nature(builder *b) {
    species list[MAX_NODE_DEFS]; int count = 0;
    for (int i = 0; i < b->c->node_count; i++) {
        const node_def *d = b->c->nodes + i; float hx = 0.3f, hz = 0.3f, any = 0;
        for (int k = 0; k < BIOME_COUNT; k++) any += d->density[k];
        if (any <= 0) continue;
        if (d->model < b->c->model_count) reach_of(b->c->models + d->model, b->c, &hx, &hz);
        /* Only what is meant for the water may stand in it. */
        species s = { .type = (u16)i, .min_y = d->min_height < 0 && d->min_height > -50 ? d->min_height : maxf(d->min_height, 0.15f), .room = maxf(maxf(hx, hz), !d->pickup && d->tool == TOOL_CHOP ? 0.9f : 0), .n = d };
        memcpy(s.density, d->density, sizeof s.density);
        list[count++] = s;
    }
    if (!count) return;
    float *thick = patches(list, count, hash_u32((u32)b->t->seed) + 5000);
    const size_t cells = (size_t)TERRAIN_N * TERRAIN_N;
    int n = scatter(b, list, count, thick, 1, OLD_NODES);
    if (n > OLD_NODES) {                                /* thin out everywhere alike instead of stopping halfway */
        for (size_t i = 0; i < cells; i++) b->mask[i] &= (u8)~MASK_THING;
        n = mini(scatter(b, list, count, thick, (float)OLD_NODES * 0.97f / (float)n, OLD_NODES), OLD_NODES);
    }
    b->out->node_count = n;
    free(thick);
}

/* ---- leftovers ----
 * Dressing on top of the finished layout with its own random numbers: loot, nodes and older props stay as they were. */
typedef struct spot { const char *id; float x, z, yaw, p; } spot;       /* p: how often it is there */
#define QUARTER (PI_F / 2)
static const spot IN_HOUSE[] = {
    { "deco_sofa", -0.3f, 1.2f, PI_F, 0.6f }, { "deco_tv", -3.4f, 1.9f, QUARTER, 0.7f }, { "deco_kitchen", 2.9f, -3.0f, 0, 0.6f }, { "deco_kitchen", 0.2f, -3.0f, 0, 0.5f }, { "deco_bookshelf", -1.9f, -3.15f, 0, 0.6f },
    { "deco_day_bed", -3.4f, 0.2f, QUARTER, 0.5f }, { "deco_bookshelf", 3.6f, -0.8f, -QUARTER, 0.5f }, { "deco_stool", 1.7f, -2.0f, 0.6f, 0.4f }, { "deco_plastic_chair", 2.6f, 1.6f, -2.2f, 0.4f } },
IN_SHOP[] = {
    { "deco_stool", 3.2f, 1.6f, 0.4f, 0.8f }, { "deco_hand_truck", -5.2f, 0.6f, 1.2f, 0.7f }, { "deco_trash_can", 5.3f, -2.1f, 0.5f, 0.7f }, { "deco_gas_bottles", -5.2f, 2.8f, 0.3f, 0.5f }, { "deco_plastic_chair", 4.6f, 2.6f, -2.4f, 0.5f }, { "deco_tv", 0.7f, -3.45f, 0, 0.5f } },
IN_BUNKER[] = {
    { "deco_army_crates", -4.2f, 1.9f, QUARTER, 0.8f }, { "deco_army_crates", 0.5f, -4.35f, 0, 0.6f }, { "deco_stool", 2.4f, 1.6f, 0, 0.7f }, { "deco_fire_barrel", -1.9f, 0.9f, 0, 0.5f }, { "deco_gas_bottles", 4.3f, 0.2f, 1, 0.5f }, { "deco_tv", -2.4f, 4.4f, PI_F, 0.4f }, { "deco_storage_cart", 2.9f, 4.2f, PI_F, 0.5f } },
IN_FACTORY[] = {
    { "deco_compressor", 9.2f, 0.6f, 0, 0.9f }, { "deco_tool_cart", 3.0f, -4.4f, 0.4f, 0.9f }, { "deco_welder", 7.3f, -4.4f, 0.5f, 0.8f }, { "deco_storage_cart", -8.9f, 5.8f, 0.2f, 0.8f }, { "deco_cement", 2.6f, 5.6f, 0.2f, 0.7f }, { "deco_cement", 4.3f, 5.7f, -0.1f, 0.6f },
    { "deco_hand_truck", 1.0f, 3.7f, 2.1f, 0.7f }, { "deco_gas_bottles", 9.2f, -5.6f, 0.4f, 0.7f }, { "deco_trash_can", -9.3f, 0.9f, 0, 0.7f }, { "deco_stool", 1.8f, -5.0f, 0, 0.6f }, { "deco_fire_barrel", 1.4f, -1.6f, 0, 0.5f }, { "deco_tool_cart", -2.7f, 1.4f, QUARTER, 0.6f } },
IN_HOSPITAL[] = {
    { "deco_wheelchair", -4.4f, 1.7f, 2.2f, 0.9f }, { "deco_wheelchair", 0.9f, -1.2f, -0.7f, 0.7f }, { "deco_trash_can", 4.6f, 1.9f, 0, 0.6f }, { "deco_sofa", -5.4f, 5.4f, PI_F, 0.7f }, { "deco_plastic_chair", 2.0f, 5.4f, PI_F, 0.8f }, { "deco_plastic_chair", 2.8f, 5.4f, 3.0f, 0.7f },
    { "deco_plastic_chair", 3.6f, 5.3f, 3.4f, 0.6f }, { "deco_tv", 6.4f, 5.4f, PI_F, 0.5f }, { "deco_stool", -5.9f, -2.6f, 0, 0.6f } },
IN_STATION[] = {
    { "deco_sofa", -5.0f, 7.9f, PI_F, 0.9f }, { "deco_storage_cart", 6.4f, 7.9f, PI_F, 0.8f }, { "deco_trash_can", -7.9f, 0.4f, 0, 0.7f }, { "deco_tool_cart", 5.0f, -2.2f, 0.2f, 0.7f }, { "deco_stool", -2.2f, -0.3f, 0, 0.8f }, { "deco_stool", 2.2f, -0.2f, 0, 0.7f },
    { "deco_army_crates", 8.3f, 2.9f, -QUARTER, 0.6f }, { "deco_plastic_chair", -3.6f, 4.4f, 0.5f, 0.7f }, { "deco_tv", -8.3f, 6.4f, QUARTER, 0.6f }, { "deco_hand_truck", 3.6f, 7.4f, 2.6f, 0.6f } };
/* Room for `s` among everything placed before, buildings count only for things outside. */
static int is_free(const builder *b, const solid *s, int indoors, float gap) {
    const world_layout *l = b->out; float hx, hz;
    for (int i = 0; i < l->prop_count + l->loot_count; i++) {
        const int loot = i >= l->prop_count; const loot_spawn *q = l->loot + (i - l->prop_count) * loot; const prop *p = l->props + (loot ? 0 : i);
        const vec3 at = loot ? q->pos : p->pos; const float yaw = loot ? q->yaw : p->yaw, scale = loot ? 1 : p->scale;
        if (hypotf(at.x - s->x, at.z - s->z) > 16) continue;
        const model_def *m = b->c->models + (loot ? b->c->loot[q->table].model : p->model);
        const float r = reach_of(m, b->c, &hx, &hz);
        if (indoors && (r > 5 || !strcmp(m->id, "house_ruin"))) continue;
        if (crosses(s, &(solid){ at.x, at.z, hx * scale, hz * scale, sinf(yaw), cosf(yaw) }, loot ? gap + 0.25f : gap)) return 0;
    }
    for (int i = 0; i < l->node_count && !indoors; i++) if (hypotf(l->nodes[i].pos.x - s->x, l->nodes[i].pos.z - s->z) < maxf(s->hx, s->hz) + 0.9f) return 0;
    return 1;
}
static int leave(builder *b, const char *id, place at, int indoors) {
    const int m = content_find_model(b->c, id);
    if (m < 0) return 0;
    solid s = { .x = at.pos.x, .z = at.pos.z, .s = sinf(at.yaw), .c = cosf(at.yaw) };
    reach_of(b->c->models + m, b->c, &s.hx, &s.hz);
    if (!indoors) { at.pos.y = ground_at(b, s.x, s.z) - 0.03f; if (on_mask(b, &s, MASK_ROAD) || at.pos.y < -0.5f) return 0; }
    if (!is_free(b, &s, indoors, indoors ? 0.08f : 0.5f)) return 0;
    prop_at(b, id, at, 1);
    return 1;
}
static void leftovers(builder *b) {
    static const struct { const char *id; const spot *list; int n; } rooms[] = {
        { "house_ruin", IN_HOUSE, COUNT(IN_HOUSE) }, { "shop_ruin", IN_SHOP, COUNT(IN_SHOP) }, { "bunker_shell", IN_BUNKER, COUNT(IN_BUNKER) }, { "factory_hall", IN_FACTORY, COUNT(IN_FACTORY) },
        { "hospital_block", IN_HOSPITAL, COUNT(IN_HOSPITAL) }, { "climate_station_hall", IN_STATION, COUNT(IN_STATION) } };
    static const char *const yard[POI_KIND_COUNT][6] = {
        [POI_DROWNED_BLOCK] = { "deco_covered_car", "deco_hydrant", "deco_trash_can", "deco_payphone", "deco_sofa", "deco_trash_can" }, [POI_GAS_STATION] = { "deco_gas_bottles", "deco_payphone", "deco_trash_can", "deco_compressor", "deco_covered_car", "deco_plastic_chair" },
        [POI_FACTORY] = { "deco_cement", "deco_welder", "deco_storage_cart", "deco_gas_bottles", "deco_trash_can", "deco_compressor" }, [POI_BUNKER] = { "deco_army_crates", "deco_fire_barrel", "deco_army_crates", "deco_gas_bottles", 0, 0 },
        [POI_CLIMATE_STATION] = { "deco_army_crates", "deco_trash_can", "deco_covered_car", "deco_cement", "deco_hydrant", "deco_storage_cart" }, [POI_RADIO_TOWER] = { "deco_army_crates", "deco_tool_cart", "deco_gas_bottles", 0, 0, 0 },
        [POI_HOSPITAL] = { "deco_wheelchair", "deco_trash_can", "deco_hydrant", "deco_wheelchair", "deco_army_crates", "deco_payphone" }, [POI_CRASH_SITE] = { "deco_army_crates", "deco_army_crates", 0, 0, 0, 0 },
        [POI_CAMP] = { "deco_fire_barrel", "deco_plastic_chair", "deco_gas_bottles", "deco_stool", "deco_day_bed", "deco_trash_can" }, [POI_START] = { "deco_plastic_chair", "deco_gas_bottles", 0, 0, 0, 0 },
    };
    b->r = rng_seed(b->t->seed ^ 0x6c656674ull);
    const int old = b->out->prop_count;
    for (int i = 0; i < old; i++) for (int k = 0; k < (int)COUNT(rooms); k++) {
        const prop q = b->out->props[i];
        if (strcmp(b->c->models[q.model].id, rooms[k].id)) continue;
        b->site = q.poi == NO_POI ? 0 : b->out->pois + q.poi; b->site_index = q.poi;
        for (int n = 0; n < rooms[k].n; n++) {
            const spot *s = rooms[k].list + n; const float turn = some(b, 0.12f);
            if (chance(b, s->p)) leave(b, s->id, in((place){ q.pos, q.yaw }, s->x, 0, s->z, s->yaw + turn), 1);
        }
    }
    for (int i = 0; i < b->out->poi_count; i++) {
        const poi *p = b->out->pois + i; b->site = p; b->site_index = i;
        for (int tries = 0, want = (int)(p->radius * 0.4f); tries < 160 && want; tries++) {
            const float a = rng_range(&b->r, 0, 2 * PI_F), d = p->radius * 0.85f * sqrtf(rng_f(&b->r)), yaw = some(b, PI_F); const char *id = yard[p->kind][rng_below(&b->r, 6)];
            if (id) want -= leave(b, id, (place){ v3(p->pos.x + d * cosf(a), 0, p->pos.z + d * sinf(a)), yaw }, 0);
        }
    }
    /* A power line beside every road */
    b->site = 0;
    for (int r = 0; r < b->plan->road_count; r++) {
        const path_point *v = b->plan->points + b->plan->roads[r].first; float next = 20, at = 0; const float side = r & 1 ? 7.5f : -7.5f;
        for (int i = 0; i + 1 < b->plan->roads[r].count; i++) {
            const float dx = v[i + 1].x - v[i].x, dz = v[i + 1].z - v[i].z, l = sqrtf(dx * dx + dz * dz);
            for (; l > 0.1f && next < at + l; next += 42) {
                const float f = (next - at) / l; const place here = { v3(lerpf(v[i].x, v[i + 1].x, f), 0, lerpf(v[i].z, v[i + 1].z, f)), atan2f(dx, dz) };
                if (chance(b, 0.7f)) leave(b, "deco_power_pole", in(here, side, 0, 0, some(b, 0.12f)), 0);
            }
            at += l;
        }
    }
}

/* ---- the first tools ----
 * Whoever arrives finds what a hatchet, a pickaxe and a fire take within sight, whatever the scatter left there.
 * After everything else and with its own random numbers, so the rest of the world stays as it was. */
static void first_steps(builder *b) {
    static const struct { const char *id; int n; float near, far; } want[] = {
        { "stick_pile", 3, 6, 12 }, { "stone_small", 3, 6, 12 }, { "bush_dry", 2, 7, 14 }, { "flint_small", 1, 7, 14 },
        { "stick_pile", 6, 13, 34 }, { "stone_small", 6, 13, 34 }, { "bush_dry", 3, 14, 34 }, { "fern", 3, 14, 34 }, { "flint_small", 3, 14, 34 } };
    if (!b->out->poi_count) return;
    const vec3 middle = b->out->pois[0].pos;
    b->r = rng_seed(b->t->seed ^ 0xf1257e9ull);
    for (int k = 0; k < (int)COUNT(want); k++) {
        const int type = content_find_node(b->c, want[k].id);
        if (type < 0) continue;
        const float turn = rng_range(&b->r, 0, 2 * PI_F);
        for (int i = 0; i < want[k].n; i++) for (int tries = 0; tries < 80; tries++) {
            /* all around, and further out only when there is no room */
            const float a = turn + ((float)i + rng_f(&b->r)) * 2 * PI_F / (float)want[k].n + (float)(tries / 8);
            const float d = rng_range(&b->r, want[k].near, want[k].far + (float)(tries / 20) * 2), yaw = rng_range(&b->r, -PI_F, PI_F), size = rng_range(&b->r, 0.95f, 1.15f);
            const solid s = { .x = middle.x + d * cosf(a), .z = middle.z + d * sinf(a), .hx = 0.35f, .hz = 0.35f, .c = 1 };
            const float y = ground_at(b, s.x, s.z);
            if (y < 0.6f || terrain_normal(b->t, s.x, s.z).y < 0.82f || on_mask(b, &s, MASK_ROAD) || !is_free(b, &s, 0, 0.35f) || b->out->node_count >= MAX_NODES) continue;
            b->out->nodes[b->out->node_count++] = (node_spawn){ .type = (u16)type, .pos = v3(s.x, y, s.z), .yaw = yaw, .scale = size };
            seat_node(b, b->out->nodes + b->out->node_count - 1);
            break;
        }
    }
}

/* ---- the woods ----
 * What grew between the trees to look at is a tree itself where it stands above a man's head: the same plants in the same
 * places, to fell like any other. After everything else and behind it in the list, so every older node keeps its number. */
enum { WOOD_CELL = 8, WOOD_N = 4096 / WOOD_CELL, WOOD_MOST = 131072 };
typedef struct wood_link { int what, next; } wood_link;
static int wood_cell(float x, float z) { return clampi((int)((z + WORLD_HALF) / WOOD_CELL), 0, WOOD_N - 1) * WOOD_N + clampi((int)((x + WORLD_HALF) / WOOD_CELL), 0, WOOD_N - 1); }
static float node_reach(const builder *b, const node_spawn *n) {
    const u16 m = b->c->nodes[n->type].model; float hx, hz;
    if (m >= b->c->model_count || !b->c->models[m].box_count) return 0;
    reach_of(b->c->models + m, b->c, &hx, &hz);
    return maxf(hx, hz) * n->scale;
}
static void woods(builder *b) {
    world_layout *o = b->out;
    int type[DECOR_COUNT], any = 0;
    for (int k = 0; k < DECOR_COUNT; k++) { type[k] = decor_trees[k].node ? content_find_node(b->c, decor_trees[k].node) : -1; any |= type[k] >= 0; }
    if (!any || !o->poi_count) return;
    /* What is in the way, by squares: ruins, wrecks and crates with their whole footprint, nodes with their place */
    const int things = o->prop_count + o->loot_count;
    int *by_node = malloc(sizeof(int) * WOOD_N * WOOD_N), *by_thing = malloc(sizeof(int) * WOOD_N * WOOD_N), *after = malloc(sizeof(int) * WOOD_MOST);
    solid *feet = malloc(sizeof(solid) * (size_t)(things + 1));
    node_spawn *found = malloc(sizeof(node_spawn) * WOOD_MOST);
    wood_link *links = 0; int link_count = 0, link_room = 0, count = 0;
    if (!by_node || !by_thing || !after || !feet || !found) die("populate: out of memory");
    for (int i = 0; i < WOOD_N * WOOD_N; i++) by_node[i] = by_thing[i] = -1;
    for (int i = 0; i < things; i++) {
        const int loot = i >= o->prop_count; const loot_spawn *q = o->loot + (loot ? i - o->prop_count : 0); const prop *p = o->props + (loot ? 0 : i);
        const vec3 at = loot ? q->pos : p->pos; const float yaw = loot ? q->yaw : p->yaw, scale = loot ? 1 : p->scale; float hx, hz;
        const float r = reach_of(b->c->models + (loot ? b->c->loot[q->table].model : p->model), b->c, &hx, &hz) * scale + 1.5f;
        feet[i] = (solid){ at.x, at.z, hx * scale, hz * scale, sinf(yaw), cosf(yaw) };
        for (float z = at.z - r; z < at.z + r + WOOD_CELL; z += WOOD_CELL) for (float x = at.x - r; x < at.x + r + WOOD_CELL; x += WOOD_CELL) {
            if (link_count == link_room && !(links = realloc(links, sizeof *links * (size_t)(link_room = link_room * 2 + 4096)))) die("populate: out of memory");
            const int cell = wood_cell(minf(x, at.x + r), minf(z, at.z + r));
            links[link_count] = (wood_link){ i, by_thing[cell] }; by_thing[cell] = link_count++;
        }
    }
    for (int i = 0; i < o->node_count; i++) { const int cell = wood_cell(o->nodes[i].pos.x, o->nodes[i].pos.z); after[i] = by_node[cell]; by_node[cell] = i; }
    const int old = o->node_count;
    const vec3 home = o->pois[0].pos;
    decor list[384];
    for (float z0 = -WORLD_HALF; z0 < WORLD_HALF; z0 += DECOR_CELL) for (float x0 = -WORLD_HALF; x0 < WORLD_HALF; x0 += DECOR_CELL) {
        const int n = world_decor(b->t, x0, z0, DECOR_CELL, DECOR_TREES, list, COUNT(list));
        for (int i = 0; i < n && old + count < WOOD_MOST; i++) {
            const decor *d = list + i;
            if (type[d->kind] < 0) continue;
            node_spawn tree = { (u16)type[d->kind], d->pos, d->yaw, d->scale };
            seat_node(b, &tree);
            tree.pos.y = minf(tree.pos.y, d->pos.y);
            const float own = node_reach(b, &tree);
            const solid s = { d->pos.x, d->pos.z, 0.5f, 0.5f, 0, 1 };
            /* Nobody arrives inside a tree */
            int free_ = !on_mask(b, &s, MASK_ROAD | MASK_BUILT) && hypotf(d->pos.x - home.x, d->pos.z - home.z) > 3;
            const int cell = wood_cell(d->pos.x, d->pos.z);
            for (int k = by_thing[cell]; k >= 0 && free_; k = links[k].next) free_ = !crosses(&s, feet + links[k].what, links[k].what >= o->prop_count ? 0.65f : 0.4f);
            for (int dz = -1; dz <= 1 && free_; dz++) for (int dx = -1; dx <= 1 && free_; dx++) {
                const int cx = cell % WOOD_N + dx, cz = cell / WOOD_N + dz;
                if (cx < 0 || cz < 0 || cx >= WOOD_N || cz >= WOOD_N) continue;
                for (int k = by_node[cz * WOOD_N + cx]; k >= 0 && free_; k = after[k]) {
                    const node_spawn *q = k < old ? o->nodes + k : found + (k - old);
                    free_ = hypotf(q->pos.x - d->pos.x, q->pos.z - d->pos.z) > 0.9f + own + node_reach(b, q);
                }
            }
            if (!free_) continue;
            found[count] = tree; after[old + count] = by_node[cell]; by_node[cell] = old + count++;
        }
    }
    /* More than there is room for: thinned out everywhere alike */
    const float keep = (float)(MAX_NODES - old) * 0.97f / (float)maxi(count, 1);
    for (int i = 0; i < count && o->node_count < MAX_NODES; i++)
        if (keep >= 1 || (float)(hash_u32((u32)i * 2654435761u + (u32)b->t->seed) >> 8) < keep * 16777216.f) o->nodes[o->node_count++] = found[i];
    o->wood_count = o->node_count - old;
    free(by_node); free(by_thing); free(after); free(feet); free(found); free(links);
}

/* ---- caves ----
 * The rock itself, and what makes the way in worth it: ore that the land around has, more of it than anywhere outside,
 * something left behind, and a glow to find it by. Last of all and at the end of every list, with dice of their own. */
static int cave_ore(const builder *b, biome w, int easy, rng *r) {
    int pick = -1; float total = 0;
    for (int pass = 0; pass < 2 && pick < 0; pass++) for (int i = 0; i < b->c->node_count; i++) {
        const node_def *d = b->c->nodes + i;
        if (d->tool != TOOL_MINE || d->pickup || (strncmp(d->id, "ore_", 4) && strncmp(d->id, "crystal_", 8)) || (easy && d->min_power > 1)) continue;
        /* The rarer kinds gain most: a cave is where one goes for them. Second pass: a land that has none of its own */
        const float share = pass ? 1 : sqrtf(d->density[w]);
        if (share <= 0) continue;
        total += share;
        if (rng_f(r) * total < share) pick = i;
    }
    return pick;
}
static void caves(builder *b) {
    world_layout *o = b->out;
    rng r = rng_seed(b->t->seed ^ 0xca7e11ull);
    b->site = 0;
    const int first = o->node_count;
    for (int i = 0; i < b->t->cave_count; i++) {
        const cave *c = &b->t->caves[i]; const cave_shape *sh = cave_shape_of(c);
        const place f = { c->pos, c->yaw };
        const biome w = terrain_biome(b->t, c->pos.x, c->pos.z);
        prop_at(b, sh->model, (place){ cave_model_pos(c), c->yaw }, 1);
        int ores = 0, loots = 0;
        for (int k = 0; k < sh->spot_count; k++) {
            const cave_spot *q = &sh->spots[k];
            place at = in(f, q->pos.x, q->pos.y, q->pos.z, q->yaw);
            const float size = rng_f(&r), kind = rng_f(&r);
            if (q->use == CAVE_ORE) {
                const int type = cave_ore(b, w, ores++ < 2, &r);         /* the first two for whoever has a pick of stone */
                if (type < 0 || o->node_count == MAX_NODES) continue;
                const node_def *d = b->c->nodes + type; const float scale = lerpf(d->min_scale, d->max_scale, 0.4f + 0.6f * size);
                o->nodes[o->node_count++] = (node_spawn){ (u16)type, v3_add(at.pos, v3(0, -0.12f * (scale > 0 ? scale : 1), 0)), at.yaw, scale > 0 ? scale : 1 };
            } else if (q->use == CAVE_LOOT) {
                /* Who came before and did not leave; where something lives, what it kept others from */
                loot_at(b, !loots++ ? (c->lair ? LOOT_BODY : LOOT_CAMP) : c->lair && loots == 2 ? LOOT_ARMS : kind < 0.5f ? LOOT_CRATE : LOOT_TOOLS, at);
            } else if (q->use == CAVE_PROP) prop_at(b, kind < 0.5f ? "cave_stalagmite" : kind < 0.85f ? "cave_rubble" : "cave_fungus", at, 0.8f + 0.5f * size);
            /* CAVE_LIGHT: the fungus that glows there is part of the cave's own rock */
        }
    }
    o->cave_nodes = o->node_count - first;
}

void world_populate(world_layout *out, const terrain *t, const struct content *c) {
    static void (*const sites[POI_KIND_COUNT])(builder *, place) = { start_site, station_site, block_site, gas_site, bunker_site, factory_site, tower_site, hospital_site, crash_site, camp_site };
    memset(out, 0, sizeof *out);
    world_plan *plan = plan_create(t->seed, (world_map)t->map, t->gen);
    builder *b = calloc(1, sizeof *b);
    u8 *mask = calloc((size_t)TERRAIN_N * TERRAIN_N, 1);
    if (!b || !mask) die("populate: out of memory");
    b->out = out; b->t = t; b->c = c; b->plan = plan; b->mask = mask; b->r = rng_seed(t->seed ^ 0xb111d5ull);
    out->poi_count = plan->poi_count; memcpy(out->pois, plan->pois, sizeof out->pois);
    for (int i = 0; i < out->poi_count; i++) out->pois[i].pos.y = terrain_height(t, out->pois[i].pos.x, out->pois[i].pos.z);
    for (int r = 0; r < plan->road_count; r++) for (int i = 0; i + 1 < plan->roads[r].count; i++) {
        const path_point *v = plan->points + plan->roads[r].first + i; const float far_ = ROAD_HALF + 2;
        const int x0 = (int)((minf(v[0].x, v[1].x) - far_ + WORLD_HALF) / 2), x1 = (int)((maxf(v[0].x, v[1].x) + far_ + WORLD_HALF) / 2);
        const int z0 = (int)((minf(v[0].z, v[1].z) - far_ + WORLD_HALF) / 2), z1 = (int)((maxf(v[0].z, v[1].z) + far_ + WORLD_HALF) / 2);
        for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) {
            float at;
            if (segment_distance((float)x * 2 + 1 - WORLD_HALF, (float)z * 2 + 1 - WORLD_HALF, v, v + 1, &at) < ROAD_HALF + 0.4f) mask[clampi(z, 0, TERRAIN_N - 1) * TERRAIN_N + clampi(x, 0, TERRAIN_N - 1)] |= MASK_ROAD;
        }
    }
    for (int i = 0; i < out->poi_count; i++) {
        b->site = out->pois + i; b->site_index = i; b->solid_count = 0;
        const place f = { b->site->pos, b->site->yaw }; const int before = out->loot_count;
        sites[b->site->kind](b, f);
        for (int k = 0; k < 20 && out->loot_count < before + 4; k++) loot_outside(b, LOOT_CRATE, f, some(b, 20), some(b, 20), some(b, 3));  /* every site is worth a visit */
    }
    b->site = 0;
    for (int i = 0; i < t->cave_count; i++) {                    /* nothing grows where the ground is cut or stands in the way to a mouth */
        const cave *v = &t->caves[i];
        const vec3 mid = v3_add(v->pos, yaw_rotate(v3(0, 0, 3), v->yaw));
        mark(b, &(solid){ mid.x, mid.z, cave_shape_of(v)->mouth_half + 7, CAVE_CRAG + 5, sinf(v->yaw), cosf(v->yaw) }, 0, MASK_BUILT | MASK_ROAD);
    }
    roadside(b);
    landmarks(b);
    nature(b);
    outcrops(b);
    leftovers(b);
    first_steps(b);
    woods(b);
    caves(b);
    free(mask); free(b); free(plan);
}

vec3 node_up(const terrain *t, const node_spawn *n, const struct content *c) {
    const node_def *d = c->nodes + n->type; const vec3 upright = { 0, 1, 0 };
    if (d->model >= c->model_count || (t->cave_count && cave_in(t, v3_add(n->pos, v3(0, 0.5f, 0))) >= 0)) return upright;    /* a cave's floor is level, whatever the hill over it does */
    const model_def *m = c->models + d->model;
    const int rock = d->tool == TOOL_MINE && !d->pickup && m->box_count;
    if (!rock && !m->lies) return upright;
    float hx, hz, height; vec3 up; reach_of(m, c, &hx, &hz);
    ground_plane(t, (place){ n->pos, n->yaw }, hx * n->scale * 0.85f, hz * n->scale * 0.85f, &height, &up);
    if (!rock || up.y >= ROCK_STEEPEST) return lean_at_most(up, LOG_STEEPEST);
    const vec3 less = lean_at_most(up, ROCK_STEEPEST);
    float top = 0;
    for (int i = 0; i < m->box_count; i++) { const box *q = c->boxes + m->box_first + i; top = maxf(top, q->center.y + q->half.y); }
    const float sunk = terrain_height(t, n->pos.x, n->pos.z) - seat_height(t, (place){ n->pos, n->yaw }, less, hx * n->scale, hz * n->scale);
    return sunk < top * n->scale * 0.45f ? less : lean_at_most(up, LOG_STEEPEST);      /* at the edge of a cliff nothing of it would be left to see */
}

int prop_boxes(const prop *p, const box *model, int count, box *out, int max) {
    if (p->up.y > 0.9998f) return 0;
    const vec3 up = yaw_rotate(p->up, -p->yaw), axis = v3(up.z, 0, -up.x);              /* the lean in the prop's own frame */
    const quat lean = quat_axis(v3_norm(axis), atan2f(v3_len(axis), up.y));
    int n = 0;
    for (int i = 0; i < count; i++) {
        const box *q = model + i;
        const float step = maxf(LEAN_STEP, 0.2f * q->half.y * p->scale);                /* coarser on what is as high as a house */
        const int nx = clampi((int)ceilf(2 * q->half.x * p->scale * fabsf(up.x / up.y) / step), 1, 6);
        const int nz = clampi((int)ceilf(2 * q->half.z * p->scale * fabsf(up.z / up.y) / step), 1, 12);
        const int ny = clampi((int)ceilf(2 * q->half.y * p->scale * sqrtf(1 - up.y * up.y) / (4 * step)), 1, 4);    /* its top is further over than its foot */
        for (int y = 0; y < ny; y++) for (int z = 0; z < nz; z++) for (int x = 0; x < nx; x++, n++) {
            if (!out) continue;
            if (n == max) return n;
            const vec3 c = v3(q->center.x + q->half.x * ((float)(2 * x + 1) / (float)nx - 1), q->center.y + q->half.y * ((float)(2 * y + 1) / (float)ny - 1), q->center.z + q->half.z * ((float)(2 * z + 1) / (float)nz - 1));
            out[n] = (box){ quat_rotate(lean, c), v3(q->half.x / (float)nx, q->half.y / (float)ny, q->half.z / (float)nz) };
        }
    }
    return n;
}
