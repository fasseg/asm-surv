/* The caves' shapes against the boxes of their models: closed all around, room enough, everything within reach. */
#include "core/def.h"
#include "sim/content.h"
#include "world/caves.h"
#include <stdio.h>
#include <stdlib.h>

static int failures;
#define CHECK(ok, ...) do { if (!(ok)) { failures++; printf("%s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static content C; static terrain T;
static const float HILL = -50;                              /* the ground lies far below: only the boxes count */

static int in_volume(const cave_volume *v, vec3 p, float more) {
    return p.x >= v->lo.x - more && p.x <= v->hi.x + more && p.y >= v->lo.y - more && p.y <= v->hi.y + more && p.z >= v->lo.z - more && p.z <= v->hi.z + more;
}
static int in_air(const cave_shape *s, vec3 p, float more) {
    for (int i = 0; i < s->volume_count; i++) if (in_volume(&s->volumes[i], p, more)) return 1;
    return 0;
}
static int in_box(const model_def *m, vec3 p, float more) {
    for (int i = 0; i < m->box_count; i++) {
        const box *b = &C.boxes[m->box_first + i];
        if (fabsf(p.x - b->center.x) < b->half.x + more && fabsf(p.y - b->center.y) < b->half.y + more && fabsf(p.z - b->center.z) < b->half.z + more) return 1;
    }
    return 0;
}

/* The space one gets to from the mouth without passing a wall, in steps of 0.2 m. The layers of boxes meet at tenths of a
 * metre, so the heights lie between those. */
enum { W = 160, D = 200, H = 32 };
#define STEP 0.2f
static u8 room[H][D][W];
static vec3 middle(int x, int y, int z) { return v3(((float)(x - W / 2) + 0.5f) * STEP, (float)y * STEP + 0.05f, -((float)z + 0.5f) * STEP); }
static int flood(const cave_shape *s, const model_def *m) {
    static struct { short x, y, z; } queue[W * D * H];
    static const int way[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    int first = 0, last = 0, lost = 0;
    memset(room, 0, sizeof room);
    room[2][0][W / 2] = 1; queue[last].x = W / 2; queue[last].y = 2; queue[last++].z = 0;
    while (first < last) {
        const int x = queue[first].x, y = queue[first].y, z = queue[first].z; first++;
        const vec3 p = middle(x, y, z);
        if (!in_air(s, p, 0) && !lost++) CHECK(0, "%s: from the mouth one gets to %.2f %.2f %.2f, outside the air", s->model, (double)p.x, (double)p.y, (double)p.z);
        if (lost > 100) break;
        for (int k = 0; k < 6; k++) {
            const int a = x + way[k][0], b = y + way[k][1], c = z + way[k][2];
            if (a < 0 || b < 0 || c < 0 || a >= W || b >= H || c >= D || room[b][c][a] || in_box(m, middle(a, b, c), 0)) continue;
            room[b][c][a] = 1; queue[last].x = (short)a; queue[last].y = (short)b; queue[last++].z = (short)c;
        }
    }
    return last;
}

/* Rays from everywhere inside: they end at a wall, or leave through the mouth. Where they end is no further out than the
 * ground is left out, 0.3 m around the volumes. */
static void closed(const cave_shape *s, const phys *p) {
    rng r = rng_seed(7);
    int rays = 0, out = 0, bad = 0;
    for (int y = 0; y < H; y += 2) for (int z = 0; z < D; z++) for (int x = z & 1; x < W; x += 2) {
        if (!room[y][z][x]) continue;
        const vec3 from = middle(x, y, z);
        for (int k = 0; k < 24 && bad < 5; k++) {
            const float h = rng_range(&r, -1, 1), a = rng_range(&r, 0, 2 * PI_F), l = sqrtf(1 - h * h);
            const vec3 d = v3(cosf(a) * l, h, sinf(a) * l);
            ray_hit hit;
            const int met = phys_raycast(p, from, d, 80, BODY_BIT(BODY_PROP), PHYS_NONE, &hit);
            rays++;
            const float t = d.z > 0 ? -from.z / d.z : 1e9f;     /* at the mouth */
            if (met && v3_dist(hit.pos, from) < t) {
                if (!in_air(s, hit.pos, 0.3f)) { bad++; CHECK(0, "%s: a wall at %.2f %.2f %.2f is outside the air", s->model, (double)hit.pos.x, (double)hit.pos.y, (double)hit.pos.z); }
                continue;
            }
            const vec3 q = v3_mad(from, d, t);
            if (d.z > 0 && fabsf(q.x) <= s->mouth_half + 0.25f && q.y >= 0 && q.y <= s->mouth_top + 0.01f) { out++; continue; }
            bad++;
            CHECK(0, "%s: from %.2f %.2f %.2f one sees out along %.3f %.3f %.3f", s->model, (double)from.x, (double)from.y, (double)from.z, (double)d.x, (double)d.y, (double)d.z);
        }
    }
    CHECK(rays > 20000 && out > 50, "%s: %d rays, %d through the mouth", s->model, rays, out);
}

/* All places a body of this size gets to from the mouth, by small steps of the real controller. */
enum { SIDE = 256 };
#define PACE 0.25f
static u8 been[SIDE][SIDE];
static void walk(const cave_shape *s, const phys *p, float radius, float height) {
    static struct { vec3 pos; } queue[SIDE * SIDE];
    int first = 0, last = 0, bad = 0;
    memset(been, 0, sizeof been);
    queue[last++].pos = v3(0, 0, -0.2f);
    while (first < last) {
        const vec3 at = queue[first++].pos;
        for (int k = 0; k < 8; k++) {
            const float a = (float)k * PI_F / 4;
            capsule_state c = { .pos = at, .vel = v3(cosf(a) * PACE * 15, 0, sinf(a) * PACE * 15), .grounded = 1 };
            for (int i = 0; i < 4; i++) phys_capsule_move(p, &c, radius, height, 0.45f, 1.0f / 60, BODY_SOLID, PHYS_NONE);
            if (bad > 5) return;
            if (c.pos.y <= -0.01f || c.pos.y >= 0.9f) bad++;
            CHECK(c.pos.y > -0.01f && c.pos.y < 0.9f, "%s: fell or rose to %.2f at %.2f %.2f", s->model, (double)c.pos.y, (double)c.pos.x, (double)c.pos.z);
            if (c.pos.z > -0.1f) continue;
            CHECK(in_air(s, v3_add(c.pos, v3(0, 0.05f, 0)), 0) && in_air(s, v3_add(c.pos, v3(0, height, 0)), 0), "%s: %.2f %.2f %.2f is outside the air", s->model, (double)c.pos.x, (double)c.pos.y, (double)c.pos.z);
            const int x = (int)floorf(c.pos.x / PACE) + SIDE / 2, z = (int)floorf(-c.pos.z / PACE);
            if (x < 0 || z < 0 || x >= SIDE || z >= SIDE || been[z][x]) continue;
            been[z][x] = 1; queue[last++].pos = c.pos;
        }
    }
}
static float reached(vec3 at) {
    float best = 1e9f;
    for (int z = 0; z < SIDE; z++) for (int x = 0; x < SIDE; x++) if (been[z][x]) best = minf(best, hypotf(((float)(x - SIDE / 2) + 0.5f) * PACE - at.x, -((float)z + 0.5f) * PACE - at.z));
    return best;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) T.height[i] = HILL;
    CHECK(cave_shape_count == 4, "%d shapes", cave_shape_count);
    for (int n = 0; n < cave_shape_count; n++) {
        const cave_shape *s = &cave_shapes[n];
        const int id = content_find_model(&C, s->model);
        CHECK(id >= 0, "no model %s", s->model);
        if (id < 0) continue;
        const model_def *m = &C.models[id];
        for (int i = 0; i < s->volume_count; i++) {
            const cave_volume *v = &s->volumes[i];
            CHECK(v->lo.x >= -s->half && v->hi.x <= s->half && v->lo.z >= -s->depth && v->hi.z <= 0 && v->lo.y >= 0 && v->hi.y <= s->top, "%s: volume %d reaches out", s->model, i);
        }
        float top = 0; for (int i = 0; i < s->volume_count; i++) top = maxf(top, s->volumes[i].hi.y);
        CHECK(top == s->top, "%s: top is %.2f, not %.2f", s->model, (double)top, (double)s->top);
        CHECK(in_air(s, v3(0, 0.1f, -0.01f), 0) && in_air(s, v3(s->mouth_half - 0.05f, 1, -0.01f), 0), "%s: no air in the mouth", s->model);
        /* The engine takes 64 of the caves nearby, and looks at 8 over one place */
        CHECK(s->volume_count <= 20, "%s: %d volumes", s->model, s->volume_count);
        for (float z = -s->depth; z < 0; z += 0.1f) for (float x = -s->half; x < s->half; x += 0.1f) {
            int over = 0;
            for (int i = 0; i < s->volume_count; i++) { const cave_volume *v = &s->volumes[i]; over += x > v->lo.x - 0.3f && x < v->hi.x + 0.3f && z > v->lo.z - 0.3f && z < v->hi.z + 0.3f; }
            if (over > 8) { CHECK(0, "%s: %d volumes over %.1f %.1f", s->model, over, (double)x, (double)z); z = 0; break; }
        }
        CHECK(hypotf(s->half, s->depth) < 48, "%s: too deep", s->model);
        phys *p = phys_create(&T);
        phys_add(p, BODY_PROP, 0, v3(0, 0, 0), 0, 1, &C.boxes[m->box_first], m->box_count);
        /* The floor is level with the mouth, and in front of it is a sill of up to a metre */
        ray_hit hit;
        for (float z = -0.52f; z < 0.5f; z += 0.1f) CHECK(phys_raycast(p, v3(0.03f, 1, z), v3(0, -1, 0), 3, BODY_SOLID, PHYS_NONE, &hit) && fabsf(hit.pos.y) < 1e-4f, "%s: no floor at z %.1f", s->model, (double)z);
        CHECK(!phys_raycast(p, v3(0, 1, 1.05f), v3(0, -1, 0), 3, BODY_SOLID, PHYS_NONE, &hit), "%s: the sill is too long", s->model);
        flood(s, m);
        closed(s, p);
        int uses[CAVE_USE_COUNT] = { 0 };
        walk(s, p, 0.35f, 1.8f);
        for (int i = 0; i < s->spot_count; i++) {
            const cave_spot *k = &s->spots[i];
            uses[k->use]++;
            CHECK(in_air(s, v3_add(k->pos, v3(0, 0.05f, 0)), 0) && k->pos.y == 0, "%s: spot %d is not inside", s->model, i);
            CHECK(!in_box(m, v3_add(k->pos, v3(0, 0.3f, 0)), k->use == CAVE_LIGHT ? 0.1f : 0.3f), "%s: spot %d, %.2f %.2f, is in the rock", s->model, i, (double)k->pos.x, (double)k->pos.z);
            CHECK(reached(k->pos) < (k->use == CAVE_LIGHT ? 0.6f : 0.3f), "%s: spot %d is %.2f m from where one gets", s->model, i, (double)reached(k->pos));
            for (int j = 0; j < i; j++) CHECK(v3_dist(k->pos, s->spots[j].pos) > (k->use == CAVE_LIGHT || s->spots[j].use == CAVE_LIGHT ? 0.6f : 1.1f), "%s: spots %d and %d are close to each other", s->model, i, j);
        }
        CHECK(uses[CAVE_ORE] >= 4 && uses[CAVE_ORE] <= 10 && uses[CAVE_LOOT] >= 1 && uses[CAVE_LOOT] <= 3 && uses[CAVE_LAIR] >= 1 && uses[CAVE_LAIR] <= 2 && uses[CAVE_LIGHT] >= 1 && uses[CAVE_LIGHT] <= 3, "%s: spots %d %d %d %d %d", s->model, uses[0], uses[1], uses[2], uses[3], uses[4]);
        /* Creatures walk on cells of a metre and need a way of 3 m all along, 2.4 m high */
        walk(s, p, 1.45f, 2.38f);
        for (int i = 0; i < s->spot_count; i++) if (s->spots[i].use == CAVE_LAIR) {
            float deep = 0; for (int z = 0; z < SIDE; z++) for (int x = 0; x < SIDE; x++) if (been[z][x]) deep = (float)z * PACE;
            CHECK(reached(s->spots[i].pos) < 0.3f, "%s: too narrow a way to spot %d, one gets to z %.1f", s->model, i, (double)-deep);
        }
        phys_destroy(p);
        printf("%s: %d boxes, %d volumes, %d spots\n", s->model, m->box_count, s->volume_count, s->spot_count);
    }
    if (failures) { printf("%d failures\n", failures); return 1; }
    puts("caves: shapes ok");
    return 0;
}
