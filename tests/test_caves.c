/* Caves: air under the ground. One cave of the tests in a hillside of 30 degrees, turned 20 ways. */
#include "sim/sim.h"
#include "world/caves.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(x, ...) do { if (!(x)) { if (failures++ < 40) { printf("FAIL %s:%d %s: ", __func__, __LINE__, #x); printf(__VA_ARGS__); printf("\n"); } } } while (0)

enum { YAWS = 20 };
#define PLAIN 20.0f
#define SLOPE 0.57735f                         /* 30 degrees */
static const vec3 MOUTH = { 3.3f, 0, -7.1f };
static content C;

static float yaw_of(int k) { return 0.1f + (float)k * 2 * PI_F / YAWS; }
static vec3 to_local(const cave *c, vec3 p) { return yaw_rotate(v3_sub(p, c->pos), -c->yaw); }
static vec3 to_world(const cave *c, vec3 l) { return v3_add(c->pos, yaw_rotate(l, c->yaw)); }

/* A plain with a hill rising away from the cave's front, its foot 6 m before the mouth */
static terrain *hillside(float yaw) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) die("out of memory");
    const float s = sinf(yaw), c = cosf(yaw);
    for (int j = 0; j < TERRAIN_N; j++) for (int i = 0; i < TERRAIN_N; i++) {
        const float dx = (float)i * TERRAIN_STEP - WORLD_HALF - MOUTH.x, dz = (float)j * TERRAIN_STEP - WORLD_HALF - MOUTH.z;
        t->height[j * TERRAIN_N + i] = PLAIN + SLOPE * clampf(6 - (s * dx + c * dz), 0, 40);
        t->splat[j * TERRAIN_N + i] = 0xf00; t->biome[j * TERRAIN_N + i] = BIOME_FOREST;
    }
    t->gen = WORLD_GEN;
    if (cave_test_add(t, MOUTH.x, MOUTH.z, yaw) != 0) die("no cave");
    return t;
}

/* Air as the test sees it: over the surface, or in a volume of the cave. wider: of the volumes, less than 0 for well inside */
static int in_cave(const terrain *t, vec3 p, float wider) {
    const cave *c = &t->caves[0];
    const cave_shape *sh = cave_shape_of(c);
    const vec3 l = to_local(c, p);
    for (int k = 0; k < sh->volume_count; k++) {
        const cave_volume *v = &sh->volumes[k];
        const float g = CAVE_GROW + wider;
        if (l.x > v->lo.x - g && l.x < v->hi.x + g && l.z > v->lo.z - g && l.z < v->hi.z + g && l.y > v->lo.y - wider && l.y < v->hi.y + g) return 1;
    }
    return 0;
}
static int is_air(const terrain *t, vec3 p, float wider) { return p.y > terrain_height(t, p.x, p.z) - wider || in_cave(t, p, wider); }

typedef struct place { terrain *t; phys *p; const cave *c; } place;
static place place_make(float yaw) {
    place w = { hillside(yaw) };
    w.p = phys_create(w.t);
    w.c = &w.t->caves[0];
    const model_def *m = &C.models[content_find_model(&C, cave_shape_of(w.c)->model)];
    phys_add(w.p, BODY_PROP, 0, cave_model_pos(w.c), w.c->yaw, 1, &C.boxes[m->box_first], m->box_count);
    return w;
}
static void place_free(place *w) { phys_destroy(w->p); free(w->t); }

static u32 roll_state = 12345;
static float roll(float lo, float hi) { roll_state = roll_state * 1664525u + 1013904223u; return lo + (hi - lo) * (float)(roll_state >> 8) / 16777216.0f; }
static vec3 any_dir(void) {
    for (;;) { const vec3 d = v3(roll(-1, 1), roll(-1, 1), roll(-1, 1)); const float l = v3_len(d); if (l > 0.2f && l <= 1) return v3_mul(d, 1 / l); }
}

/* The ground alone: a ray runs through air to where it hits, and what it hits is rock */
static void ground_ray_is_right(const place *w, vec3 o, vec3 d, float far_, const char *what) {
    ray_hit h;
    const int hit = phys_raycast(w->p, o, d, far_, BODY_BIT(BODY_TERRAIN), PHYS_NONE, &h);
    const float end = hit ? h.t : far_;
    for (float s = 0.06f; s < end - 0.06f; s += 0.05f) {
        const vec3 p = v3_mad(o, d, s);
        if (!is_air(w->t, p, 0.04f)) { const vec3 l = to_local(w->c, p); CHECK(0, "%s: through rock at %.2f of %.2f, local %.2f %.2f %.2f, yaw %.2f", what, (double)s, (double)end, (double)l.x, (double)l.y, (double)l.z, (double)w->c->yaw); return; }
    }
    if (!hit) return;
    /* Rock behind it, or a sliver of it too thin to find behind: then the place itself is at the rock's face */
    const vec3 p = v3_mad(o, d, h.t + 0.06f), l = to_local(w->c, p);
    CHECK(!is_air(w->t, p, -0.04f) || !is_air(w->t, h.pos, -1e-4f), "%s: stopped in air at %.2f, local %.2f %.2f %.2f, yaw %.2f", what, (double)h.t, (double)l.x, (double)l.y, (double)l.z, (double)w->c->yaw);
    CHECK(v3_dot(h.normal, d) < 0.01f, "%s: hit from behind, normal %.2f %.2f %.2f", what, (double)h.normal.x, (double)h.normal.y, (double)h.normal.z);
}

static void rays(const place *w) {
    const cave *c = w->c;
    int through_door = 0, entered = 0;
    /* From inside: the walls hold, but for the door */
    for (int i = 0; i < 400; i++) {
        const vec3 from = to_world(c, v3(roll(-4, 4), roll(0.3f, 2.5f), roll(-9.5f, -1)));
        const vec3 d = i < 60 ? v3_norm(v3_sub(to_world(c, v3(roll(-0.6f, 0.6f), roll(0.2f, 2.2f), 0)), from)) : any_dir();
        ground_ray_is_right(w, from, d, 80, "from inside");
        ray_hit h;
        if (!phys_raycast(w->p, from, d, 80, BODY_SOLID, PHYS_NONE, &h)) { through_door++; CHECK(is_air(w->t, v3_mad(from, d, 80), 0), "out through the rock"); continue; }
        const vec3 l = to_local(c, h.pos);
        const int inside = fabsf(l.x) < 5.0f && l.y > -0.05f && l.y < 3.0f && l.z > -10.1f && l.z < 0.01f;
        if (!inside) { through_door++; CHECK(l.z > 0 && h.pos.y > terrain_height(w->t, h.pos.x, h.pos.z) - 0.05f, "out of the room at local %.2f %.2f %.2f, yaw %.2f", (double)l.x, (double)l.y, (double)l.z, (double)c->yaw); }
        if (!inside) {                                           /* and then it went through the door */
            const vec3 lo = to_local(c, from), ld = yaw_rotate(d, -c->yaw);
            const vec3 at = v3_mad(lo, ld, (-0.1f - lo.z) / ld.z);
            CHECK(ld.z > 0 && fabsf(at.x) < 0.81f && at.y > -0.01f && at.y < 2.41f, "through the wall at %.2f %.2f", (double)at.x, (double)at.y);
        }
    }
    CHECK(through_door >= 55, "%d rays left by the door", through_door);
    /* From outside: into the room by the door only */
    for (int i = 0; i < 400; i++) {
        const float a = roll(0, 2 * PI_F), r = roll(8, 40);
        vec3 from = v3(c->pos.x + r * cosf(a), 0, c->pos.z + r * sinf(a));
        if (i < 80) from = to_world(c, v3(roll(-1.5f, 1.5f), 0, roll(2, 12)));
        from.y = terrain_height(w->t, from.x, from.z) + roll(0.5f, i < 80 ? 1.9f : 15);
        if (in_cave(w->t, from, 0.5f)) continue;
        const vec3 to = to_world(c, v3(roll(-4.5f, 4.5f), roll(0.2f, 2.6f), roll(-9.5f, -0.6f))), d = v3_norm(v3_sub(to, from));
        ground_ray_is_right(w, from, d, 80, "from outside");
        ray_hit h;
        if (!phys_raycast(w->p, from, d, 80, BODY_SOLID, PHYS_NONE, &h)) { CHECK(0, "a ray at the hill hits nothing"); continue; }
        const vec3 l = to_local(c, h.pos);
        if (!(fabsf(l.x) < 4.95f && l.y > -0.05f && l.y < 2.95f && l.z > -10.05f && l.z < -0.25f)) continue;
        entered++;
        const vec3 lo = to_local(c, from), ld = yaw_rotate(d, -c->yaw);
        const vec3 at = v3_mad(lo, ld, (-0.1f - lo.z) / ld.z);
        CHECK(ld.z < 0 && lo.z > 0 && fabsf(at.x) < 0.81f && at.y > -0.01f && at.y < 2.41f, "into the room through the hill at %.2f %.2f, from local %.1f %.1f %.1f", (double)at.x, (double)at.y, (double)lo.x, (double)lo.y, (double)lo.z);
    }
    CHECK(entered >= 10, "%d rays came in by the door", entered);
}

/* A body under its own weight */
static void fall(const place *w, capsule_state *b, float seconds, vec3 push) {
    for (int i = 0; i < (int)(seconds * SIM_HZ); i++) {
        b->vel.x = push.x; b->vel.z = push.z;
        b->vel.y = maxf(b->vel.y - 20 * SIM_DT, -50);
        phys_capsule_move(w->p, b, 0.35f, 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE);
    }
}
static void bodies(const place *w) {
    const cave *c = w->c;
    /* Dropped all over the hill: each comes to rest on the ground, the roof or the floor, none in the rock */
    for (int j = -6; j <= 6; j++) for (int i = -6; i <= 6; i++) {
        const vec3 l = v3((float)i * 1.45f, 0, -5 + (float)j * 1.7f);
        capsule_state b = { .pos = to_world(c, l) };
        b.pos.y = terrain_height(w->t, b.pos.x, b.pos.z) + 4;
        fall(w, &b, 4, v3(0, 0, 0));
        const vec3 at = to_local(c, b.pos);
        CHECK(is_air(w->t, v3_add(b.pos, v3(0, 0.05f, 0)), 0), "in the rock at local %.2f %.2f %.2f, yaw %.2f", (double)at.x, (double)at.y, (double)at.z, (double)c->yaw);
        CHECK(b.pos.y >= terrain_floor(w->t, b.pos) - 0.001f, "under its floor");
        CHECK(at.y > -0.06f || at.z > -0.2f || at.z < -10.3f || fabsf(at.x) > 5.2f, "fell to %.2f under the floor at local %.2f %.2f, yaw %.2f", (double)at.y, (double)at.x, (double)at.z, (double)c->yaw);
    }
    /* Inside, running at the walls every way: still in the room, or out by the door and on the ground */
    for (int k = 0; k < 16; k++) for (int from = 0; from < 3; from++) {
        const float a = (float)k * PI_F / 8 + 0.05f;
        capsule_state b = { .pos = to_world(c, v3(from == 1 ? 3.5f : from == 2 ? -3 : 0, 0.02f, from == 1 ? -8.5f : from == 2 ? -2 : -5)) };
        fall(w, &b, 3, v3_mul(yaw_rotate(v3(sinf(a), 0, cosf(a)), c->yaw), 7.5f));
        const vec3 at = to_local(c, b.pos);
        const int inside = fabsf(at.x) < 4.9f - 0.34f && at.z > -10 + 0.24f && at.z < -0.2f + 0.36f && fabsf(at.y) < 0.03f;
        const int out = at.z > 0 && fabsf(b.pos.y - terrain_height(w->t, b.pos.x, b.pos.z)) < 0.06f;
        CHECK(inside || out, "direction %d from %d ends at local %.2f %.2f %.2f, yaw %.2f", k, from, (double)at.x, (double)at.y, (double)at.z, (double)c->yaw);
    }
}

/* What gets below the ground beside a cave comes up again, what is in it stays */
static void floors(const place *w) {
    const cave *c = w->c;
    const float floor_y = c->pos.y;
    const vec3 in = to_world(c, v3(1, 0.4f, -6)), under = to_world(c, v3(1, -1.5f, -6)), beside = to_world(c, v3(7.5f, 1, -6)), over = to_world(c, v3(1, 3.6f, -8)), far_ = to_world(c, v3(60, -3, 20));
    CHECK(terrain_floor(w->t, in) == floor_y, "in the room %.3f, floor %.3f", (double)terrain_floor(w->t, in), (double)floor_y);
    CHECK(terrain_floor(w->t, under) == floor_y, "under the room");
    CHECK(terrain_floor(w->t, beside) == terrain_height(w->t, beside.x, beside.z) && beside.y < terrain_height(w->t, beside.x, beside.z), "in the rock beside it");
    CHECK(terrain_floor(w->t, over) == terrain_height(w->t, over.x, over.z) && over.y < terrain_height(w->t, over.x, over.z), "in the rock over it");
    CHECK(terrain_floor(w->t, far_) == terrain_height(w->t, far_.x, far_.z), "away from it");
    const vec3 top = v3(over.x, terrain_height(w->t, over.x, over.z) + 2, over.z);
    CHECK(terrain_floor(w->t, top) == terrain_height(w->t, top.x, top.z), "on the hill over it");
    CHECK(cave_in(w->t, in) == 0 && cave_in(w->t, under) < 0 && cave_in(w->t, beside) < 0 && cave_in(w->t, top) < 0, "cave_in");
    capsule_state b = { .pos = beside };
    fall(w, &b, 0.1f, v3(0, 0, 0));
    CHECK(fabsf(b.pos.y - terrain_height(w->t, b.pos.x, b.pos.z)) < 0.05f, "a body in the rock comes up: %.2f", (double)(b.pos.y - terrain_height(w->t, b.pos.x, b.pos.z)));
    b = (capsule_state){ .pos = under };
    fall(w, &b, 0.1f, v3(0, 0, 0));
    CHECK(is_air(w->t, v3_add(b.pos, v3(0, 0.05f, 0)), 0) && b.pos.y >= floor_y - 0.01f, "a body under the floor comes up, in the room or on the hill");
    cave_box air[8];
    CHECK(caves_air(w->t, c->pos, 100, air, 8) == cave_shape_of(c)->volume_count && caves_air(w->t, v3(c->pos.x + 200, 0, c->pos.z), 100, air, 8) == 0, "caves_air");
}

/* ---- in the game ---- */
/* The shell's boxes, with a door of 3.2 m in place of its own of 1.6 m if asked: paths are looked for on cells of 1 m,
 * and through a door hardly wider than the one who walks there is not a way on every grid */
static box shell[16]; static int shell_boxes;
static void shell_make(int m, int wide) {
    shell_boxes = C.models[m].box_count;
    if (shell_boxes > (int)COUNT(shell)) die("shell");
    memcpy(shell, &C.boxes[C.models[m].box_first], (size_t)shell_boxes * sizeof(box));
    for (int i = 0; i < shell_boxes && wide; i++) {
        box *b = &shell[i];
        if (b->center.z < 4.9f || b->half.z > 0.2f) continue;     /* the front */
        if (b->center.x == 0) b->half.x = 1.6f;
        else { b->center.x = b->center.x < 0 ? -3.3f : 3.3f; b->half.x = 1.7f; }
    }
}
static sim *world(float yaw, int wide) {
    sim *s = sim_create_on(&C, 7, hillside(yaw));
    phys_destroy(s->phys);
    s->phys = phys_create(s->ground);
    world_layout *l = s->layout;
    l->prop_count = l->node_count = l->poi_count = l->loot_count = 0;
    s->piece_top = s->device_top = s->container_top = 0;
    memset(s->pieces, 0, sizeof s->pieces); memset(s->devices, 0, sizeof s->devices); memset(s->containers, 0, sizeof s->containers);
    for (int i = 0; i < MAX_PIECES; i++) s->pieces[i].def = s->pieces[i].device = NONE16;
    const cave *c = &s->ground->caves[0];
    const int m = content_find_model(&C, cave_shape_of(c)->model);
    l->props[l->prop_count++] = (prop){ (u16)m, 0xffff, cave_model_pos(c), c->yaw, 1, { 0, 1, 0 } };
    shell_make(m, wide);
    phys_add(s->phys, BODY_PROP, 0, cave_model_pos(c), c->yaw, 1, shell, shell_boxes);
    s->cheats.no_weather = 1;
    s->time = (0.5 - 0.33) * DAY_SECONDS;
    s->players[0].cheats.god = 1;
    return s;
}
static vec3 where(const sim *s) { return to_local(&s->ground->caves[0], s->players[0].body.pos); }
static void walk(sim *s, float yaw, float seconds, int sprint, int jump) {
    const sim_input in = { .move_z = -1, .yaw = yaw, .sprint = (u8)sprint, .jump = (u8)jump };
    for (int i = 0; i < (int)(seconds * SIM_HZ); i++) sim_tick(s, &in, 1, 0, 0);
}
static void player_walks(float yaw) {
    sim *s = world(yaw, 0);
    const cave *c = &s->ground->caves[0];
    player *p = &s->players[0];
    for (int sprint = 0; sprint < 2; sprint++) {
        p->body.pos = to_world(c, v3(0.2f, 0, 7));
        p->body.pos.y = terrain_height(s->ground, p->body.pos.x, p->body.pos.z);
        p->body.vel = v3(0, 0, 0);
        p->life.stamina = 100;
        walk(s, c->yaw, sprint ? 4 : 7, sprint, 0);
        vec3 l = where(s);
        CHECK(l.z < -8.5f && fabsf(l.y) < 0.02f && fabsf(l.x) < 4.6f, "%s in: local %.2f %.2f %.2f, yaw %.2f", sprint ? "runs" : "walks", (double)l.x, (double)l.y, (double)l.z, (double)yaw);
        CHECK(cave_in(s->ground, v3_add(p->body.pos, v3(0, 1, 0))) == 0, "is in the cave");
        walk(s, c->yaw + PI_F, sprint ? 4 : 7, sprint, 0);
        l = where(s);
        CHECK(l.z > 3 && fabsf(p->body.pos.y - terrain_height(s->ground, p->body.pos.x, p->body.pos.z)) < 0.06f, "%s out: local %.2f %.2f %.2f, yaw %.2f", sprint ? "runs" : "walks", (double)l.x, (double)l.y, (double)l.z, (double)yaw);
    }
    /* Jumping inside, on the spot and along the room: down on the floor again, never out through the roof */
    p->body.pos = to_world(c, v3(0, 0, -2)); p->body.vel = v3(0, 0, 0); p->life.stamina = 100;
    float highest = 0;
    for (int i = 0; i < 6 * SIM_HZ; i++) {
        const sim_input in = { .move_z = i < 3 * SIM_HZ ? 0 : -1, .yaw = c->yaw, .jump = i % 50 < 2 };
        sim_tick(s, &in, 1, 0, 0);
        const vec3 l = where(s);
        highest = maxf(highest, l.y);
        CHECK(l.y > -0.02f && l.y < 1.2f && fabsf(l.x) < 4.6f && l.z < 0 && l.z > -9.8f, "jumping: local %.2f %.2f %.2f, yaw %.2f", (double)l.x, (double)l.y, (double)l.z, (double)yaw);
    }
    CHECK(highest > 0.5f, "jumped %.2f high", (double)highest);
    walk(s, c->yaw, 1, 0, 0);
    CHECK(fabsf(where(s).y) < 0.02f && p->body.grounded, "back on the floor");
    /* Put into the rock he is on the hill at once, not in the dark for ever */
    p->body.pos = to_world(c, v3(8, 1, -6)); p->body.vel = v3(0, 0, 0);
    walk(s, c->yaw, 0.1f, 0, 0);
    CHECK(fabsf(p->body.pos.y - terrain_height(s->ground, p->body.pos.x, p->body.pos.z)) < 0.3f, "out of the rock: %.2f under the hill", (double)(terrain_height(s->ground, p->body.pos.x, p->body.pos.z) - p->body.pos.y));
    sim_destroy(s);
}

/* A hunter finds the way in to the one inside, and out again after the one who left */
static int came_in, came_out, went;
static void creature_walks(float yaw, const char *kind, int wide) {
    sim *s = world(yaw, wide);
    const cave *c = &s->ground->caves[0];
    player *p = &s->players[0];
    p->body.pos = to_world(c, v3(3.5f, 0, -8)); p->body.vel = v3(0, 0, 0);
    vec3 from = to_world(c, v3(9, 0, 5));                         /* to the side: the door is not straight ahead */
    from.y = terrain_height(s->ground, from.x, from.z) + 0.1f;
    const int k = creature_spawn(s, content_find_creature(&C, kind), from, 0);
    CHECK(k >= 0, "no %s", kind);
    if (k < 0) { sim_destroy(s); return; }
    creature *it = &s->creatures[k];
    const sim_input still = { .yaw = c->yaw };
    int t = 0, in = 0;
    for (; t < 40 * SIM_HZ && !in; t++) {
        it->mode = CM_CHASE; it->target = 0; it->timer = 9; it->hp = 1e6f;
        sim_tick(s, &still, 1, 0, 0);
        const vec3 l = to_local(c, it->body.pos);
        in = l.z < -1.5f && fabsf(l.x) < 4.9f && fabsf(l.y) < 0.1f;
        CHECK(is_air(s->ground, v3_add(it->body.pos, v3(0, 0.3f, 0)), 0.05f), "%s in the rock at local %.2f %.2f %.2f", kind, (double)l.x, (double)l.y, (double)l.z);
    }
    vec3 l = to_local(c, it->body.pos);
    CHECK(in || !wide, "%s did not come in within 40 s: local %.2f %.2f %.2f, yaw %.2f", kind, (double)l.x, (double)l.y, (double)l.z, (double)yaw);
    if (!in) it->body.pos = to_world(c, v3(1, 0, -6));           /* to see whether it finds out */
    const float in_seconds = (float)t / SIM_HZ;
    p->body.pos = to_world(c, v3(-10, 0, 9));
    p->body.pos.y = terrain_height(s->ground, p->body.pos.x, p->body.pos.z);
    int out = 0;
    for (t = 0; t < 40 * SIM_HZ && !out; t++) {
        it->mode = CM_CHASE; it->target = 0; it->timer = 9; it->hp = 1e6f;
        sim_tick(s, &still, 1, 0, 0);
        l = to_local(c, it->body.pos);
        out = l.z > 2 && fabsf(it->body.pos.y - terrain_height(s->ground, it->body.pos.x, it->body.pos.z)) < 0.2f;
        CHECK(is_air(s->ground, v3_add(it->body.pos, v3(0, 0.3f, 0)), 0.05f), "%s in the rock at local %.2f %.2f %.2f", kind, (double)l.x, (double)l.y, (double)l.z);
    }
    CHECK(out || !wide, "%s did not come out within 40 s: local %.2f %.2f %.2f, yaw %.2f", kind, (double)l.x, (double)l.y, (double)l.z, (double)yaw);
    if (getenv("TRACE")) printf("  %s, door %s, yaw %.2f: in %s after %.1f s, out %s after %.1f s\n", kind, wide ? "wide" : "narrow", (double)yaw, in ? "yes" : "no", (double)in_seconds, out ? "yes" : "no", (double)t / SIM_HZ);
    went += !wide; came_in += in && !wide; came_out += out && !wide;
    sim_destroy(s);
}

/* Away from every cave nothing is different, to the bit */
static void elsewhere(void) {
    terrain *plain = calloc(1, sizeof *plain), *with = malloc(sizeof *with);
    if (!plain || !with) die("out of memory");
    terrain_generate(plain, 7, MAP_REGION, 0);
    memcpy(with, plain, sizeof *with);
    with->gen = WORLD_GEN;
    with->caves[with->cave_count++] = (cave){ CAVE_TEST, 0, v3(900, terrain_height(with, 900, -700), -700), 1.1f };
    with->caves[with->cave_count++] = (cave){ CAVE_TEST, 0, v3(-300, terrain_height(with, -300, 420), 420), 4 };
    phys *a = phys_create(plain), *b = phys_create(with);
    int rays_hit = 0;
    for (int i = 0; i < 60000; i++) {
        vec3 o = v3(roll(-1900, 1900), 0, roll(-1900, 1900));
        const int close_by = i % 4 == 0;                          /* some right beside a cave, just out of its reach */
        if (close_by) { const float t = roll(0, 2 * PI_F), r = roll(CAVE_REACH + 0.5f, 90); o = v3(with->caves[i / 4 % 2].pos.x + r * cosf(t), 0, with->caves[i / 4 % 2].pos.z + r * sinf(t)); }
        else if (hypotf(o.x - 900, o.z + 700) < 400 || hypotf(o.x + 300, o.z - 420) < 400) continue;
        o.y = terrain_height(plain, o.x, o.z) + roll(-3, 30);
        const float fa = terrain_floor(plain, o), fb = terrain_floor(with, o), h = terrain_height(plain, o.x, o.z);
        CHECK(!memcmp(&fa, &fb, 4) && !memcmp(&fa, &h, 4), "terrain_floor differs");
        if (o.y < h) continue;
        vec3 d = any_dir();
        if (close_by) { const cave *c = &with->caves[i / 4 % 2]; const vec3 away = v3_norm(v3(o.x - c->pos.x, 0, o.z - c->pos.z)); if (v3_dot(d, away) < 0) d = v3_sub(d, v3_mul(away, 2 * v3_dot(d, away))); }
        ray_hit ha = { 0 }, hb = { 0 };
        const float reach = close_by ? 300 : roll(5, 300);
        const int ra = phys_raycast(a, o, d, reach, BODY_SOLID, PHYS_NONE, &ha), rb = phys_raycast(b, o, d, reach, BODY_SOLID, PHYS_NONE, &hb);
        CHECK(ra == rb && (!ra || (!memcmp(&ha.t, &hb.t, 4) && !memcmp(&ha.pos, &hb.pos, sizeof ha.pos) && !memcmp(&ha.normal, &hb.normal, sizeof ha.normal))), "a ray differs");
        rays_hit += ra;
        if (i % 8) continue;
        capsule_state ca = { .pos = v3(o.x, h + roll(0, 0.5f), o.z), .vel = v3(roll(-8, 8), roll(-6, 3), roll(-8, 8)) }, cb = ca;
        for (int k = 0; k < 20; k++) {
            phys_capsule_move(a, &ca, 0.35f, 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE); phys_capsule_move(b, &cb, 0.35f, 1.8f, 0.45f, SIM_DT, BODY_SOLID, PHYS_NONE);
            ca.vel.y -= 0.3f; cb.vel.y -= 0.3f;
        }
        CHECK(!memcmp(&ca.pos, &cb.pos, sizeof ca.pos) && !memcmp(&ca.vel, &cb.vel, sizeof ca.vel) && ca.grounded == cb.grounded, "a body differs");
    }
    CHECK(rays_hit > 5000, "%d rays hit", rays_hit);
    /* A hillside is found for the cave of the tests, and the ground before it is level */
    vec3 at; float yaw;
    CHECK(cave_test_site(plain, &at, &yaw), "no hillside");
    const vec3 n = terrain_normal(plain, at.x, at.z);
    CHECK(n.y > 0.82f && n.y < 0.9f && v3_dot(v3_norm(v3(n.x, 0, n.z)), yaw_rotate(v3(0, 0, 1), yaw)) > 0.9f, "the hillside: normal %.2f %.2f %.2f, yaw %.2f", (double)n.x, (double)n.y, (double)n.z, (double)yaw);
    phys_destroy(a); phys_destroy(b); free(plain); free(with);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    elsewhere();
    for (int k = 0; k < YAWS; k++) {
        place w = place_make(yaw_of(k));
        floors(&w);
        rays(&w);
        bodies(&w);
        place_free(&w);
    }
    for (int k = 0; k < YAWS; k += 3) player_walks(yaw_of(k));
    const int every = getenv("ALL") ? 1 : 3;
    for (int k = 0; k < YAWS; k += every) creature_walks(yaw_of(k), k / every % 3 == 2 ? "scavenger" : "wolf", 1);
    for (int k = 1; k < YAWS; k += 2 * every) creature_walks(yaw_of(k), "wolf", 0);
    printf("  the shell's own door of 1.6 m: %d of %d found in, %d out\n", came_in, went, came_out);
    printf(failures ? "caves: FAILED, %d\n" : "caves: ok\n", failures);
    return failures != 0;
}
