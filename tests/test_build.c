#include "base_fixture.h"

#define Y 10.1f                    /* top of a foundation on the flat ground */
#define Q (PI_F * 0.5f)

static int alive_count(const sim *s) { int n = 0; for (int i = 0; i < s->piece_top; i++) n += s->pieces[i].used; return n; }

static placement aim(sim *s, const char *id, vec3 from, vec3 at, float yaw) {
    placement p;
    build_snap(s, 0, P(id), from, v3_norm(v3_sub(at, from)), yaw, &p);
    return p;
}
static void expect_at(placement p, vec3 pos, float yaw, int line) {
    if (!p.ok || v3_dist(p.pos, pos) > 0.01f || fabsf(remainderf(p.yaw - yaw, 2 * PI_F)) > 0.002f) {
        failures++;
        printf("line %d: ok %d (%s) at %.3f %.3f %.3f yaw %.3f, expected %.3f %.3f %.3f yaw %.3f\n", line, p.ok, p.why, (double)p.pos.x, (double)p.pos.y, (double)p.pos.z, (double)p.yaw,
               (double)pos.x, (double)pos.y, (double)pos.z, (double)yaw);
    }
}
#define EXPECT_AT(p, pos, yaw) expect_at(p, pos, yaw, __LINE__)

/* A closed house of w x d modules with a door in the first wall and floors as roof. Returns the doorway's door. */
static int house(sim *s, vec3 at, float yaw, int w, int d, int storeys, const char *tier) {
    char foundation[40], wall[40], doorway[40], door[40], floor[40];
    snprintf(foundation, 40, "foundation_%s", tier); snprintf(wall, 40, "wall_%s", tier); snprintf(doorway, 40, "doorway_%s", tier);
    snprintf(door, 40, "door_%s", tier); snprintf(floor, 40, "floor_%s", tier);
    int leaf = -1;
    for (int l = 0; l <= storeys; l++) {
        for (int z = 0; z < d; z++) for (int x = 0; x < w; x++)
            CHECK(put(s, l ? floor : foundation, v3_add(at, yaw_rotate(v3(3 * (float)x, 3 * (float)l, 3 * (float)z), yaw)), yaw) >= 0, "%s", last_message(s));
        if (l == storeys) break;
        for (int x = 0; x < w; x++) for (int side = 0; side < 2; side++) {
            const vec3 p = v3_add(at, yaw_rotate(v3(3 * (float)x, 3 * (float)l, side ? 3 * (float)d - 1.5f : -1.5f), yaw));
            const int entry = !l && !x && !side;
            CHECK(put(s, entry ? doorway : wall, p, yaw) >= 0, "%s", last_message(s));
            if (entry) CHECK((leaf = put(s, door, p, yaw)) >= 0, "%s", last_message(s));
        }
        for (int z = 0; z < d; z++) for (int side = 0; side < 2; side++)
            CHECK(put(s, wall, v3_add(at, yaw_rotate(v3(side ? 3 * (float)w - 1.5f : -1.5f, 3 * (float)l, 3 * (float)z), yaw)), yaw + Q) >= 0, "%s", last_message(s));
    }
    return leaf;
}

static void test_snap(void) {
    sim *s = make_sim(flat);
    stand(s, 0, 10, 6);
    const vec3 eye = v3(0, 11.65f, 4.5f);
    placement p = aim(s, "foundation_wood", eye, v3(0, 10, 0), 0);
    EXPECT_AT(p, v3(0, Y, 0), 0);
    const float yaw = 0.4f;
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), yaw) >= 0);
    tick(s);
#define LOCAL(x, y, z) v3_add(v3(0, Y, 0), yaw_rotate(v3(x, y, z), yaw))
    const vec3 near_eye = v3(0, 11.65f, 3.5f);
    p = aim(s, "foundation_wood", v3_add(LOCAL(3.4f, 0, 0), v3(0, 1.6f, 3)), v3_add(LOCAL(3.2f, 0, 0), v3(0, -0.1f, 0)), 0.3f);
    EXPECT_AT(p, LOCAL(3, 0, 0), yaw);
    CHECK(put(s, "foundation_wood", p.pos, p.yaw) >= 0);
    p = aim(s, "wall_wood", near_eye, LOCAL(0, 0, -1.3f), 0.1f);
    EXPECT_AT(p, LOCAL(0, 0, -1.5f), yaw + PI_F);                                   /* its outside, local +z, looks away from the floor */
    p = aim(s, "wall_wood", near_eye, LOCAL(0, 0, -1.3f), Q);                       /* turned by the player */
    EXPECT_AT(p, LOCAL(0, 0, -1.5f), yaw);
    p = aim(s, "doorway_wood", near_eye, LOCAL(-1.3f, 0, 0), Q);
    EXPECT_AT(p, LOCAL(-1.5f, 0, 0), yaw + Q);
    const int gate = put(s, "doorway_wood", p.pos, p.yaw);
    CHECK(gate >= 0);
    p = aim(s, "door_wood", near_eye, LOCAL(-1.5f, 2.6f, 0), 0);
    EXPECT_AT(p, LOCAL(-1.5f, 0, 0), yaw + Q);
    p = aim(s, "door_wood", v3(20, 12, 20), v3(20, 10, 18), 0);
    CHECK(!p.ok && !strcmp(p.why, "Needs a doorway"), "%s", p.why);
    p = aim(s, "pillar_wood", near_eye, LOCAL(1.3f, 0, -1.3f), 0);
    CHECK(p.ok && v3_dist(p.pos, LOCAL(1.5f, 0, -1.5f)) < 0.01f, "%s", p.why);
    CHECK(put(s, "wall_wood", LOCAL(0, 0, -1.5f), yaw) >= 0);
    /* Looking at the inner face of the wall's top puts the floor on the near side. */
    p = aim(s, "floor_wood", near_eye, LOCAL(0, 2.8f, -1.4f), yaw);
    EXPECT_AT(p, LOCAL(0, 3, 0), yaw);
    p = aim(s, "roof_wood", near_eye, LOCAL(0, 2.8f, -1.4f), yaw + PI_F);
    EXPECT_AT(p, LOCAL(0, 3, 0), yaw + PI_F);
    p = aim(s, "wall_wood", near_eye, LOCAL(0, 2.85f, -1.4f), yaw);
    EXPECT_AT(p, LOCAL(0, 3, -1.5f), yaw);
    p = aim(s, "stairs_wood", near_eye, LOCAL(0, 0, 0), yaw + Q);
    EXPECT_AT(p, LOCAL(0, 0, 0), yaw + Q);
    /* Props turn freely, stand on floors and ground, small ones hang on walls */
    p = aim(s, "table", near_eye, LOCAL(0, 0, 0.2f), 1.234f);
    EXPECT_AT(p, LOCAL(0, 0, 0.2f), 1.234f);
    p = aim(s, "lamp", near_eye, LOCAL(0.2f, 1.8f, -1.4f), 0);
    CHECK(p.ok && fabsf(p.pos.y - (Y + 1.7f)) < 0.05f, "%s", p.why);
    CHECK(put(s, "lamp", p.pos, p.yaw) >= 0, "%s", last_message(s));
    p = aim(s, "table", v3(20, 12, 20), v3(20, 10, 18), 0.5f);
    EXPECT_AT(p, v3(20, 10, 18), 0.5f);
    p = aim(s, "table", v3(20, 12, 20), v3(20, 12, 0), 0.5f);
    CHECK(p.pos.y < 10.01f);                                                       /* falls down onto the ground ahead */
    p = aim(s, "floor_wood", v3(20, 12, 20), v3(20, 10, 18), 0);
    CHECK(!p.ok && p.why[0]);
    /* Refusals */
    CHECK(put(s, "wall_wood", LOCAL(0, 0, -1.5f), yaw) < 0);
    CHECK(!strcmp(last_message(s), "Already built here"), "%s", last_message(s));
    CHECK(put(s, "foundation_wood", v3(1, Y, 1), 0) < 0);
    CHECK(put(s, "table", v3(30, 14, 30), 0) < 0);
    s->players[0].body.pos = LOCAL(0, 0, 0);
    build_command(s, 0, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)P("table"), .pos = LOCAL(0, 0, 0.2f) });
    CHECK(!strcmp(last_message(s), "You are in the way"), "%s", last_message(s));
    build_command(s, 0, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)P("table"), .pos = v3(12, 10, 0) });
    CHECK(!strcmp(last_message(s), "Too far away"), "%s", last_message(s));
    build_command(s, 0, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)P("table"), .pos = v3(NAN, 10, 0) });
    CHECK(!strcmp(last_message(s), "Outside the region"), "%s", last_message(s));
    s->creatures[0] = (creature){ .used = 1, .body.pos = LOCAL(3, 0, 0) };
    s->creature_top = 1;
    C.creatures[0].radius = 0.4f; C.creatures[0].height = 1;
    CHECK(put(s, "table", LOCAL(3, 0, 0), 0) < 0);
    s->creatures[0].used = 0;
#undef LOCAL
    free_sim(s);
}

/* Walls in a row, a click each: the next one goes to an edge beside it at the same height, the outside out, and on top
 * only for who looks up */
static void test_wall_row(void) {
    for (int turn = 0; turn < 4; turn++) {
        sim *s = make_sim(flat);
        const float yaw = (float)turn * 0.4f;
        #define LOCAL(x, y, z) v3_add(v3(0, Y, 0), yaw_rotate(v3(x, y, z), yaw))
        CHECK(put(s, "foundation_wood", LOCAL(0, 0, 0), yaw) >= 0 && put(s, "foundation_wood", LOCAL(3, 0, 0), yaw) >= 0);
        const vec3 eye = LOCAL(0.2f, 1.65f, 0.9f), at = LOCAL(0, 1.2f, -1.4f);
        vec3 placed[5];
        for (int click = 0; click < 5; click++) {                                  /* without moving the mouse */
            const placement p = aim(s, "wall_wood", eye, at, 0);
            CHECK(p.ok && fabsf(p.pos.y - Y) < 0.01f, "turn %d, wall %d: %s at height %.1f", turn, click, p.why, (double)(p.pos.y - Y));
            const vec3 l = yaw_rotate(v3_sub(p.pos, v3(1.5f * cosf(yaw), Y, -1.5f * sinf(yaw))), -yaw), out = yaw_rotate(v3(0, 0, 1), p.yaw - yaw);     /* from the middle of both plates */
            CHECK(v3_dot(l, out) > 1, "turn %d, wall %d at %.1f %.1f shows its inside to the outside", turn, click, (double)l.x, (double)l.z);
            CHECK(fabsf(l.x) > 0.1f || fabsf(l.z) > 0.1f, "in between two plates");
            CHECK(click || v3_dist(p.pos, LOCAL(0, 0, -1.5f)) < 0.01f);
            CHECK(click != 1 || v3_dist(p.pos, placed[0]) < 3.05f, "the second wall %.1f m away", (double)v3_dist(p.pos, placed[0]));
            placed[click] = p.pos;
            CHECK(put(s, "wall_wood", p.pos, p.yaw) >= 0, "%s", last_message(s));
        }
        /* The sixth edge is too far from there: nothing more to do down here. Up there, for who looks at the top */
        placement p = aim(s, "wall_wood", eye, at, 0);
        CHECK(!p.ok && !strcmp(p.why, "Already built here"), "%s at height %.1f", p.why, (double)(p.pos.y - Y));
        p = aim(s, "wall_wood", eye, LOCAL(0, 2.8f, -1.4f), 0);
        CHECK(p.ok && v3_dist(p.pos, LOCAL(0, 3, -1.5f)) < 0.01f && fabsf(remainderf(p.yaw - yaw - PI_F, 2 * PI_F)) < 0.01f, "%s at height %.1f", p.why, (double)(p.pos.y - Y));
        /* With a floor on top the edge above is not meant from below either */
        CHECK(put(s, "floor_wood", LOCAL(0, 3, 0), yaw) >= 0, "%s", last_message(s));
        p = aim(s, "wall_wood", eye, at, 0);
        CHECK(!p.ok && fabsf(p.pos.y - Y) < 0.01f, "at height %.1f", (double)(p.pos.y - Y));
        /* A wall between the two halves still goes in when the floor is aimed at */
        p = aim(s, "wall_wood", eye, LOCAL(1.45f, 0, 0), 0);
        CHECK(p.ok && v3_dist(p.pos, LOCAL(1.5f, 0, 0)) < 0.01f, "%s", p.why);
        #undef LOCAL
        free_sim(s);
    }
}

static float slope_ground(float x, float z) { (void)z; return x < 0 ? 10 : 10 + x * 0.25f; }
static float steep_ground(float x, float z) { (void)z; return 10 + x; }
static void test_ground(void) {
    sim *s = make_sim(slope_ground);
    placement p = aim(s, "foundation_wood", v3(20, 17.5f, 4), v3(20, 15, 0), 0);
    EXPECT_AT(p, v3(20, 15.475f, 0), 0);                                          /* 0.1 m above its highest corner */
    CHECK(put(s, "foundation_wood", p.pos, 0) >= 0, "%s", last_message(s));
    CHECK(put(s, "foundation_wood", v3(23, p.pos.y, 0), 0) < 0);
    CHECK(!strcmp(last_message(s), "Ground is too high"), "%s", last_message(s));
    CHECK(put(s, "foundation_wood", v3(17, p.pos.y, 0), 0) < 0);
    CHECK(!strcmp(last_message(s), "Ground is too low"), "%s", last_message(s));
    free_sim(s);
    s = make_sim(steep_ground);
    p = aim(s, "foundation_wood", v3(0, 13, 4), v3(0, 10, 0), 0);
    CHECK(!p.ok && !strcmp(p.why, "Ground is too steep"), "%s", p.why);
    free_sim(s);
}

static void test_costs(void) {
    sim *s = make_sim(flat);
    s->players[0].cheats.build_free = 0;
    s->players[0].bag[0] = stack_make(&C, I_WOOD, 30, 50);
    const int f = put(s, "foundation_wood", v3(0, Y, 0), 0);
    CHECK(f >= 0, "%s", last_message(s));
    CHECK(slots_count(s->players[0].bag, BAG_SLOTS, I_WOOD) == 26);
    CHECK(s->players[0].skill[SKILL_BUILDING] > 0);
    CHECK(s->players[0].stats.built == 1);
    stand(s, 3, 10, 0);
    s->pieces[f].hp = 100;
    build_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = (u32)f });
    CHECK(s->pieces[f].hp == 200 && slots_count(s->players[0].bag, BAG_SLOTS, I_WOOD) == 24);
    build_command(s, 0, &(sim_cmd){ .kind = CMD_UPGRADE_PIECE, .a = (u32)f });
    CHECK(s->pieces[f].def == P("foundation_scrap") && slots_count(s->players[0].bag, BAG_SLOTS, I_WOOD) == 20);
    build_command(s, 0, &(sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = (u32)f });
    CHECK(alive_count(s) == 0 && slots_count(s->players[0].bag, BAG_SLOTS, I_WOOD) == 22);
    slots_take(s->players[0].bag, BAG_SLOTS, I_WOOD, 20);
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) < 0 && slots_count(s->players[0].bag, BAG_SLOTS, I_WOOD) == 2 && s->piece_top == 0);
    C.pieces[P("table")].research = 0;
    CHECK(put(s, "table", v3(5, 10, 0), 0) < 0 && !strcmp(last_message(s), "Not researched yet"), "%s", last_message(s));
    C.pieces[P("table")].research = NONE16;
    /* What a chest held falls out when it breaks */
    s->players[0].cheats.build_free = 1;
    const int chest = put(s, "chest", v3(5, 10, 0), 0);
    s->containers[dev(s, chest)->container].slot[3] = stack_make(&C, I_STEEL, 7, 50);
    piece_damage(s, (u32)chest, 1000, DMG_BLUNT, NOBODY);
    int steel = 0;
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used && s->drops[i].stack.item == I_STEEL) steel += s->drops[i].stack.count;
    CHECK(steel == 7 && !s->devices[0].used && !s->containers[0].used);
    const int wall = put(s, "table", v3(8, 10, 0), 0);
    C.pieces[P("table")].resist[DMG_FIRE] = 0.5f;
    piece_damage(s, (u32)wall, 100, DMG_FIRE, NOBODY);
    NEAR(s->pieces[wall].hp, 150, 0.01f);
    free_sim(s);
}

/* Furniture beside walls and other furniture: pushed clear, not refused */
/* Building, upgrading and mending with what lies in the chests around */
static void test_costs_from_chests(void) {
    sim *s = make_sim(flat);
    const int near = put(s, "chest", v3(4, Y, 0), 0), far = put(s, "chest", v3(20, Y, 0), 0), out = put(s, "chest", v3(-45, Y, 0), 0);
    container *const a = &s->containers[dev(s, near)->container], *const b = &s->containers[dev(s, far)->container], *const c = &s->containers[dev(s, out)->container];
    s->players[0].cheats.build_free = 0;
    c->slot[0] = stack_make(&C, I_WOOD, 100, 50);
    stand(s, 0, 10, 2);
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) < 0 && !strcmp(last_message(s), "Needs 4 wood"), "%s", last_message(s));
    s->players[0].bag[0] = stack_make(&C, I_WOOD, 1, 50); a->slot[2] = stack_make(&C, I_WOOD, 2, 50);
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) < 0 && !strcmp(last_message(s), "Needs 4 wood, 1 missing"), "%s", last_message(s));
    CHECK(s->players[0].bag[0].count == 1 && a->slot[2].count == 2, "all or nothing");
    /* the bag first, then the nearest chest */
    b->slot[0] = stack_make(&C, I_WOOD, 30, 50);
    const int f = put(s, "foundation_wood", v3(0, Y, 0), 0);
    CHECK(f >= 0 && stack_empty(&s->players[0].bag[0]) && stack_empty(&a->slot[2]) && b->slot[0].count == 29, "%s", last_message(s));
    stand(s, 3, 10, 0);
    if (f >= 0) {
        s->pieces[f].hp = 100;
        build_command(s, 0, &(sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = (u32)f });
        CHECK(s->pieces[f].hp == 200 && b->slot[0].count == 27, "%d", b->slot[0].count);
        build_command(s, 0, &(sim_cmd){ .kind = CMD_UPGRADE_PIECE, .a = (u32)f });
        CHECK(s->pieces[f].def == P("foundation_scrap") && b->slot[0].count == 23, "%d", b->slot[0].count);
    }
    /* A chest that is gone counts no more, one that comes does, wherever its number was before */
    s->players[0].cheats.build_free = 1;
    u16 near_by[STOCK_CHESTS];
    CHECK(stock_chests(s, 0, s->players[0].body.pos, near_by) == 2);
    piece_destroy(s, (u32)near, NOBODY);
    CHECK(stock_chests(s, 0, s->players[0].body.pos, near_by) == 1 && &s->containers[near_by[0]] == b);
    const int again = put(s, "chest", v3(-30, Y, 0), 0);
    CHECK(again == near && stock_chests(s, 0, s->players[0].body.pos, near_by) == 2 && &s->containers[near_by[0]] == b && near_by[1] == dev(s, again)->container);
    sim_rebuild(s);
    CHECK(stock_chests(s, 0, s->players[0].body.pos, near_by) == 2);
    CHECK(c->slot[0].count == 100, "out of reach");
    free_sim(s);
}

static void test_furniture_slides(void) {
    for (int turn = 0; turn < 3; turn++) {
        sim *s = make_sim(flat);
        CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) >= 0 && put(s, "wall_wood", v3(0, Y, -1.5f), 0) >= 0 && put(s, "wall_wood", v3(-1.5f, Y, 0), Q) >= 0);
        const float yaw = (float)turn * 0.4f;
        const vec3 eye = v3(1.2f, Y + 1.6f, 1.2f);
        /* On the floor right in the corner, and at the wall just above it */
        const vec3 at[] = { { -1.3f, Y, -1.3f }, { -1.35f, Y, 0 }, { 0, Y + 0.3f, -1.4f }, { -1.3f, Y + 0.2f, -1.4f } };
        for (int i = 0; i < 4; i++) {
            const placement p = aim(s, "chest", eye, at[i], yaw);
            CHECK(p.ok && fabsf(p.pos.y - Y) < 0.01f && p.pos.x > -1.5f && p.pos.z > -1.5f && hypotf(p.pos.x - at[i].x, p.pos.z - at[i].z) < 1.2f, "turn %d, %d: %s at %.2f %.2f %.2f", turn, i, p.why, (double)p.pos.x, (double)p.pos.y, (double)p.pos.z);
        }
        /* A second one beside the first */
        placement p = aim(s, "chest", eye, at[0], yaw);
        CHECK(put(s, "chest", p.pos, p.yaw) >= 0, "%s", last_message(s));
        const vec3 first = p.pos;
        p = aim(s, "chest", eye, v3_add(first, v3(0.5f, 0, 0)), yaw);
        CHECK(p.ok && v3_dist(p.pos, first) > 0.5f, "%s", p.why);
        CHECK(put(s, "chest", p.pos, p.yaw) >= 0, "%s", last_message(s));
        free_sim(s);
    }
}

/* The next foundation goes to the side they look at, not to the one they stand on */
static void test_far_side(void) {
    static const float way[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
    for (int from = 0; from < 4; from++) for (int to = 0; to < 4; to++) for (int far = -1; far < 3; far++) {
        if (from == to || (far < 0 && (from + 2) % 4 != to)) continue;     /* -1: at the middle of the plate, over to the far side */
        sim *s = make_sim(flat);
        CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) >= 0);
        const float back = 2.3f, out = (float[]){ 0, 1.0f, 1.45f, 2.2f }[far + 1];
        stand(s, way[from][0] * back, 10, way[from][1] * back);
        const vec3 eye = v3(way[from][0] * back, 11.65f, way[from][1] * back);
        const placement p = aim(s, "foundation_wood", eye, v3(way[to][0] * out, far < 2 ? Y : 10, way[to][1] * out), 0);
        CHECK(p.ok && v3_dist(p.pos, v3(way[to][0] * 3, Y, way[to][1] * 3)) < 0.05f, "from side %d to side %d, %.1f m out: %s at %.1f %.1f", from, to, (double)out, p.why, (double)p.pos.x, (double)p.pos.z);
        free_sim(s);
    }
    /* Out of reach or no room there: it says so and does not jump to another side */
    sim *s = make_sim(flat);
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) >= 0);
    placement p = aim(s, "foundation_wood", v3(0, 11.65f, 4.0f), v3(0, Y, -0.9f), 0);
    CHECK(!p.ok && !strcmp(p.why, "Too far away") && p.pos.z < -2, "%s at %.1f %.1f", p.why, (double)p.pos.x, (double)p.pos.z);
    stand(s, 0, 10, -2.3f);
    p = aim(s, "foundation_wood", v3(0, 11.65f, 2.3f), v3(0, Y, -0.9f), 0);
    CHECK(!p.ok && !strcmp(p.why, "You are in the way") && p.pos.z < -2, "%s at %.1f %.1f", p.why, (double)p.pos.x, (double)p.pos.z);
    free_sim(s);
}

/* What the building help says rests on a piece is what falls when it goes, and that takes a second click */
static void test_removal_warns(void) {
    int most = 0;
    for (int i = 0;; i++) {
        sim *s = make_sim(flat);
        house(s, v3(0, Y, 0), 0.7f, 2, 2, 2, "wood");
        put(s, "table", v3(0, Y, 0), 0);
        run(s, 0.3f);
        if (i >= s->piece_top) { free_sim(s); break; }
        if (!s->pieces[i].used) { free_sim(s); continue; }
        const int rests = build_rests(s, (u32)i), before = alive_count(s);
        most = maxi(most, rests);
        const vec3 at = s->pieces[i].pos;
        stand(s, at.x, at.y, at.z);
        const sim_cmd go = { .kind = CMD_REMOVE_PIECE, .a = (u32)i };
        build_command(s, 0, &go);
        if (rests) {
            CHECK(alive_count(s) == before && strstr(last_message(s), "on this"), "piece %d: %s", i, last_message(s));
            s->tick += (TEAR_SECONDS + 1) * SIM_HZ;                  /* too late */
            build_command(s, 0, &go);
            CHECK(alive_count(s) == before);
            build_command(s, 0, &go);
        }
        CHECK(alive_count(s) == before - 1, "piece %d stays: %s", i, last_message(s));
        run(s, 4);
        CHECK(before - 1 - alive_count(s) == rests, "piece %d: %d said to rest on it, %d fell", i, rests, before - 1 - alive_count(s));
        free_sim(s);
    }
    CHECK(most >= 3, "%d at most", most);
}

static void test_house_and_collapse(void) {
    sim *s = make_sim(flat);
    const int door = house(s, v3(0, Y, 0), 0.7f, 3, 3, 2, "wood");
    run(s, 0.2f);
    const int total = alive_count(s);
    CHECK(total == 9 + 9 + 9 + 24 + 1, "%d", total);
    for (int i = 0; i < s->piece_top; i++) CHECK(s->pieces[i].stability > 0.05f, "piece %d %g", i, (double)s->pieces[i].stability);
    CHECK(s->room_count == 2, "%d rooms", s->room_count);
    CHECK(is_sheltered(s, v3(0, Y, 0)) && !is_sheltered(s, v3(-8, 10, 0)));
    /* The door: open lets the player through */
    vec3 hinge; float yaw;
    piece_pose(&s->pieces[door], &C.pieces[s->pieces[door].def], &hinge, &yaw);
    NEAR(v3_dist(hinge, s->pieces[door].pos), 0.6f, 1e-3f);
    /* The middle foundation goes: inner floors stay up, held by the walls around */
    for (int i = 0; i < 9; i++) if (v3_dist(s->pieces[i].pos, v3_add(v3(0, Y, 0), yaw_rotate(v3(3, 0, 3), 0.7f))) < 0.1f) { piece_destroy(s, (u32)i, NOBODY); break; }
    run(s, 0.5f);
    CHECK(alive_count(s) == total - 1, "%d", alive_count(s));
    /* Without any foundation everything comes down, over several ticks, with parts left over */
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && C.pieces[s->pieces[i].def].shape == SHAPE_FOUNDATION) piece_destroy(s, (u32)i, NOBODY);
    int ticks = 0, events = 0;
    while (alive_count(s) && ticks < 300) { tick(s); ticks++; events += count_events(s, EV_PIECE_COLLAPSED); }
    CHECK(ticks > 3 && ticks < 60, "%d ticks", ticks);
    CHECK(events == total - 9, "%d", events);
    int drops = 0;
    for (int i = 0; i < MAX_DROPS; i++) drops += s->drops[i].used;
    CHECK(drops > 0 && s->structure_dirty == 0);
    /* A lone tower only takes along what it carried */
    CHECK(put(s, "foundation_wood", v3(0, Y, 0), 0) >= 0 && put(s, "foundation_wood", v3(9, Y, 0), 0) >= 0);
    CHECK(put(s, "wall_wood", v3(0, Y, 1.5f), 0) >= 0 && put(s, "wall_wood", v3(0, Y + 3, 1.5f), 0) >= 0 && put(s, "wall_wood", v3(9, Y, 1.5f), 0) >= 0);
    CHECK(put(s, "chest", v3(9, Y, 0), 0) >= 0);
    tick(s);
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && v3_dist(s->pieces[i].pos, v3(0, Y, 0)) < 0.1f) piece_destroy(s, (u32)i, NOBODY);
    run(s, 0.5f);
    CHECK(alive_count(s) == 3, "%d", alive_count(s));
    free_sim(s);
}

static void test_spans(void) {
    static const char *const tiers[4] = { "wood", "scrap", "concrete", "composite" };
    int span[4];
    for (int t = 0; t < 4; t++) {
        sim *s = make_sim(flat);
        char id[40];
        snprintf(id, 40, "foundation_%s", tiers[t]); CHECK(put(s, id, v3(0, Y, 0), 0) >= 0);
        snprintf(id, 40, "wall_%s", tiers[t]); CHECK(put(s, id, v3(1.5f, Y, 0), Q) >= 0);
        snprintf(id, 40, "floor_%s", tiers[t]);
        span[t] = 0;
        while (span[t] < 60 && put(s, id, v3(3 + 3 * (float)span[t], Y + 3, 0), 0) >= 0) span[t]++;
        CHECK(!strcmp(last_message(s), "Too far from support"), "%s", last_message(s));
        run(s, 0.3f);                                                             /* what may be built also holds */
        CHECK(alive_count(s) == span[t] + 2, "%s: %d of %d", tiers[t], alive_count(s), span[t] + 2);
        free_sim(s);
    }
    printf("spans from a wall: wood %d, scrap %d, concrete %d, composite %d modules\n", span[0], span[1], span[2], span[3]);
    CHECK(span[0] >= 2 && span[0] < span[1] && span[1] <= span[2] && span[2] < span[3]);
}

/* Walks at the door from outside. Returns how far behind it the way ends. */
static float walk(const sim *s, vec3 door, float yaw) {
    capsule_state c = { .pos = v3_add(door, yaw_rotate(v3(0, 0.05f, -1.2f), yaw)) };
    for (int i = 0; i < 90; i++) {
        c.vel = yaw_rotate(v3(0, -1, 2), yaw);
        phys_capsule_move(s->phys, &c, 0.35f, 1.8f, 0.4f, SIM_DT, BODY_SOLID, PHYS_NONE);
    }
    return yaw_rotate(v3_sub(c.pos, door), -yaw).z;
}

static void test_rooms(void) {
    for (int turn = 0; turn < 3; turn++) {
        sim *s = make_sim(flat);
        const float yaw = (float)turn * 0.9f;
        const vec3 at = v3(-37.3f, Y, 51.7f);
        const int door = house(s, at, yaw, 2, 2, 1, "scrap");
        run(s, 0.1f);
        const vec3 in = v3_add(at, yaw_rotate(v3(1, 0, 1), yaw));
        const room *r = room_at(s, in);
        CHECK(r && r->airtight && r->cells == 4, "turn %d, rooms %d", turn, s->room_count);
        CHECK(!room_at(s, v3_add(in, v3(0, 3.2f, 0))) && !room_at(s, v3_add(at, yaw_rotate(v3(-3, 0, 0), yaw))));
        stand(s, s->pieces[door].pos.x + 1, Y, s->pieces[door].pos.z + 1);
        build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .a = (u32)door });
        CHECK(s->pieces[door].open);
        run(s, 0.1f);
        r = room_at(s, in);
        CHECK(r && !r->airtight, "open door");
        CHECK(walk(s, s->pieces[door].pos, yaw) > 1);
        build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .a = (u32)door });
        run(s, 0.1f);
        CHECK(room_at(s, in) && room_at(s, in)->airtight);
        CHECK(walk(s, s->pieces[door].pos, yaw) < 0);
        /* A hole in the roof ends the room */
        for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used && C.pieces[s->pieces[i].def].shape == SHAPE_FLOOR) { piece_destroy(s, (u32)i, NOBODY); break; }
        run(s, 0.1f);
        CHECK(!room_at(s, in));
        free_sim(s);
    }
    /* Pitched roofs over a house two modules deep, ridge in the middle */
    sim *s = make_sim(flat);
    for (int z = 0; z < 2; z++) CHECK(put(s, "foundation_wood", v3(0, Y, 3 * (float)z), 0) >= 0);
    CHECK(put(s, "wall_wood", v3(0, Y, -1.5f), 0) >= 0 && put(s, "wall_wood", v3(0, Y, 4.5f), 0) >= 0);
    for (int z = 0; z < 2; z++) for (int x = 0; x < 2; x++) CHECK(put(s, "wall_wood", v3(x ? 1.5f : -1.5f, Y, 3 * (float)z), Q) >= 0);
    CHECK(put(s, "roof_wood", v3(0, Y + 3, 0), PI_F) >= 0, "%s", last_message(s));
    CHECK(put(s, "roof_wood", v3(0, Y + 3, 3), 0) >= 0, "%s", last_message(s));
    run(s, 0.1f);
    CHECK(room_at(s, v3(0, Y, 0)) && room_at(s, v3(0, Y, 0))->airtight && room_at(s, v3(0, Y, 0))->cells == 4);
    CHECK(is_sheltered(s, v3(0, Y, 0)));
    /* Two games side by side don't mix up their rooms */
    sim *other = make_sim(flat);
    run(other, 0.1f);
    CHECK(!room_at(other, v3(0, Y, 0)) && room_at(s, v3(0, Y, 0)));
    free_sim(other);
    free_sim(s);
}

static void test_weather(void) {
    sim *s = make_sim(flat);
    house(s, v3(0, Y, 0), 0, 1, 1, 1, "wood");
    const int inside = put(s, "table", v3(0, Y, 0), 0), outside = put(s, "table", v3(6, 10, 0), 0);
    s->weather.acid = 1; s->weather.wind = 25;
    run(s, 61);
    CHECK(s->pieces[inside].hp == 200 && s->pieces[outside].hp < 192 && s->pieces[outside].hp > 150, "%g %g", (double)s->pieces[inside].hp, (double)s->pieces[outside].hp);
    s->cheats.no_weather = 1;
    const float hp = s->pieces[outside].hp;
    run(s, 11);
    CHECK(s->pieces[outside].hp == hp);
    free_sim(s);
}

static void test_speed(void) {
    sim *s = make_sim(flat);
    s->cheats.no_weather = 0; s->weather.acid = 1;
    double t = now_ms();
    for (int k = 0; s->piece_top < 2000 && k < 40; k++) house(s, v3(-150 + 32 * (float)(k % 8), Y, -150 + 32 * (float)(k / 8)), (float)k * 0.1f, 5, 5, 2, "concrete");
    const int n = alive_count(s);
    printf("%d pieces placed, %.3f ms each\n", n, (now_ms() - t) / n);
    CHECK(n >= 2000);
    run(s, 0.1f);
    t = now_ms();
    double worst = 0;
    const int ticks = 600;
    for (int i = 0; i < ticks; i++) {
        if (i % 30 == 0) s->structure_dirty = s->rooms_dirty = 1;
        const double a = now_ms();
        tick(s);
        worst = fmax(worst, now_ms() - a);
    }
    const double mean = (now_ms() - t) / ticks;
    printf("%d pieces, changed twice a second: %.3f ms per tick, worst %.3f ms\n", n, mean, worst);
    CHECK(mean < 1);
    t = now_ms();
    int ok = 0;
    for (int i = 0; i < 1000; i++) {
        placement p;
        build_snap(s, 0, P(i & 1 ? "wall_wood" : "floor_wood"), v3(-150, Y + 1.6f, -150), look_dir((float)i * 0.01f, sinf((float)i) * 0.8f), 0, &p);
        ok += p.ok;
    }
    printf("build_snap %.4f ms, %d of 1000 valid\n", (now_ms() - t) / 1000, ok);
    free_sim(s);
}

/* Working everything out again after loading must not change what happens next. */
static u64 play(int reload) {
    sim *s = make_sim(flat);
    const int door = house(s, v3(0, Y, 0), 0.2f, 3, 2, 1, "wood");
    const int bat = put(s, "battery", v3(0, Y, 3), 0), heat = put(s, "heater", v3(3, Y, 3), 0), sun = put(s, "solar", v3(-6, 10, 0), 0);
    wire(s, bat, heat, LINK_POWER); wire(s, sun, bat, LINK_POWER);
    dev(s, bat)->stored = 100;
    s->pieces[door].open = 1; s->rooms_dirty = 1;
    s->weather.acid = 1;
    run(s, 15);
    for (int i = 0; i < 3; i++) piece_destroy(s, (u32)i, NOBODY);
    run(s, 0.1f);
    if (reload) sim_rebuild(s);
    s->players[0].life.sleeping = 1;
    run(s, 20);
    s->players[0].life.sleeping = 0;
    run(s, 10);
    u64 h = sim_hash(s);
    h = hash_bytes(s->rooms, sizeof s->rooms, h);
    for (int i = 0; i < s->piece_top; i++) h = hash_bytes(&s->pieces[i].stability, 4, h);
    free_sim(s);
    return h;
}

/* The game's own data: every piece can be placed and all devices run together. */
static void test_real_content(void) {
    if (content_load(&C, "common/data")) { failures++; printf("%s\n", C.error); return; }
    sim *s = make_sim(flat);
    s->players[0].life.health = 100;
    int n = 0, last = -1;
    for (int i = 0; i < C.piece_count; i++) {
        const piece_def *d = &C.pieces[i];
        const vec3 at = v3(-60 + 8 * (float)(n % 12), Y, -60 + 8 * (float)(n / 12));
        if (d->shape != SHAPE_PROP && d->shape != SHAPE_FOUNDATION && d->shape != SHAPE_FENCE) continue;
        const vec3 spot = d->shape == SHAPE_FOUNDATION ? at : v3(at.x, 10, at.z);
        const int k = put(s, d->id, spot, 0.3f);
        CHECK(k >= 0, "%s: %s", d->id, last_message(s));
        if (k < 0) continue;
        n++;
        if (s->pieces[k].device == NONE16) continue;
        if (last >= 0) for (int kind = 0; kind < 3; kind++) wire(s, last, k, kind);
        last = k;
    }
    static const char *const tiers[4] = { "wood", "scrap", "concrete", "composite" };
    for (int i = 0; i < 4; i++) {
        const int before = alive_count(s);
        house(s, v3(60, Y, -60 + 30 * (float)i), 0.5f, 4, 3, 2, tiers[i]);
        run(s, 0.5f);
        CHECK(alive_count(s) == before + 12 * 3 + 14 * 2 + 1, "%s: %d", tiers[i], alive_count(s) - before);
        const room *r = room_at(s, v3(60, Y, -60 + 30 * (float)i));
        CHECK(r && r->cells == 12 && r->airtight == (i > 1), "%s", tiers[i]);
    }
    run(s, 20);
    const int plot = put(s, "farm_plot", v3(-80, 10, -80), 0);
    container *bed = &s->containers[dev(s, plot)->container];
    const int egg = content_find_item(&C, "egg"), berries = content_find_item(&C, "berries");
    bed->slot[0] = stack_make(&C, egg, 1, 50);
    bed->slot[1] = stack_make(&C, berries, 1, 50);
    run(s, 0.5f);
    CHECK(slots_count(bed->slot, 4, egg) == 1 && slots_count(bed->slot, 4, berries) == 0);
    const int before = alive_count(s);
    for (int i = 0; i < s->piece_top; i += 2) piece_damage(s, (u32)i, 1e7f, DMG_EXPLOSIVE, NOBODY);
    run(s, 2);
    CHECK(alive_count(s) < before / 2 + 20);
    printf("real content: %d kinds placed, %d pieces left after the bang\n", n, alive_count(s));
    free_sim(s);
}

/* --- a server: every base for itself, and over several ticks --- */

/* A hall of n x n modules with pillars inside, so that its floors hold however wide it is */
static void hall(sim *s, vec3 at, int n, int storeys, const char *tier) {
    char foundation[40], wall[40], floor[40], pillar[40];
    snprintf(foundation, 40, "foundation_%s", tier); snprintf(wall, 40, "wall_%s", tier); snprintf(floor, 40, "floor_%s", tier); snprintf(pillar, 40, "pillar_%s", tier);
    int failed = 0;
    for (int l = 0; l <= storeys; l++) {
        const float y = 3 * (float)l, far = 3 * (float)n - 1.5f;
        for (int z = 0; z < n; z++) for (int x = 0; x < n; x++) failed += put(s, l ? floor : foundation, v3_add(at, v3(3 * (float)x, y, 3 * (float)z)), 0) < 0;
        if (l == storeys) break;
        for (int k = 0; k < n; k++) {
            failed += put(s, wall, v3_add(at, v3(3 * (float)k, y, -1.5f)), 0) < 0;
            failed += put(s, wall, v3_add(at, v3(3 * (float)k, y, far)), 0) < 0;
            failed += put(s, wall, v3_add(at, v3(-1.5f, y, 3 * (float)k)), Q) < 0;
            failed += put(s, wall, v3_add(at, v3(far, y, 3 * (float)k)), Q) < 0;
        }
        for (int z = 0; z < n - 1; z += 2) for (int x = 0; x < n - 1; x += 2) failed += put(s, pillar, v3_add(at, v3(3 * (float)x + 1.5f, y, 3 * (float)z + 1.5f)), 0) < 0;
    }
    CHECK(!failed, "%d pieces of a hall not built: %s", failed, last_message(s));
}
static int settle(sim *s) {
    int ticks = 0;
    for (; ticks < 5000 && (s->structure_dirty || s->rooms_dirty); ticks++) tick(s);
    CHECK(!s->structure_dirty && !s->rooms_dirty, "not settled in %d ticks", ticks);
    return ticks;
}
static int rooms_used(const sim *s) { int n = 0; for (int i = 0; i < s->room_count; i++) n += s->rooms[i].used; return n; }
/* The same pieces stand in both, as firmly, with the same sides indoors, and the rooms are the same wherever one asks */
static void same_world(const sim *a, const sim *b, const char *when) {
    int pieces = 0, firm = 0, sides = 0, rooms = 0;
    CHECK(a->piece_top == b->piece_top, "%s: tops %d %d", when, a->piece_top, b->piece_top);
    for (int i = 0; i < mini(a->piece_top, b->piece_top); i++) {
        const piece *x = &a->pieces[i], *y = &b->pieces[i];
        pieces += x->used != y->used;
        if (!x->used || !y->used) continue;
        firm += x->stability != y->stability;
        sides += x->room_sides != y->room_sides;
        for (int k = 0; k < 2; k++) {
            const vec3 at = v3_add(x->pos, v3(k ? 0.8f : -0.8f, 1, k ? -0.8f : 0.8f));
            const room *r = room_at(a, at), *q = room_at(b, at);
            rooms += !r != !q || (r && (r->cells != q->cells || r->airtight != q->airtight));
        }
    }
    CHECK(!pieces && !firm && !sides && !rooms && rooms_used(a) == rooms_used(b), "%s: %d pieces differ, %d stabilities, %d sides, %d rooms; %d and %d rooms",
          when, pieces, firm, sides, rooms, rooms_used(a), rooms_used(b));
}

static void test_groups(void) {
    sim *alone = make_sim(flat), *server = make_sim(flat);
    sim_go_online(server);
    int door = -1, far_door = -1;
    for (int k = 0; k < 2; k++) {
        sim *s = k ? server : alone;
        hall(s, v3(0, Y, 0), 14, 6, "concrete");
        door = house(s, v3(300, Y, 80), 0.6f, 3, 3, 2, "wood");
        far_door = house(s, v3(-200, Y, -140), 0, 4, 2, 1, "scrap");
    }
    CHECK(alive_count(server) > 1800 && alive_count(server) == alive_count(alone), "%d", alive_count(server));
    const u16 big = server->pieces[0].base, small = server->pieces[door].base, other = server->pieces[far_door].base;
    CHECK(big != small && small != other && big != other && server->bases[big].pieces > 1500 && alone->pieces[door].base == 0, "three bases on a server, one alone");

    /* The hall takes more than a tick to solve; the houses do not wait for it for ever */
    tick(server);
    CHECK(!build_settled(server, big), "1,800 pieces are not solved in a tick");
    const int ticks = settle(server);
    CHECK(ticks >= 2 && ticks < 40, "%d ticks", ticks);
    settle(alone);
    same_world(alone, server, "built");
    printf("a server: %d pieces in 3 bases, the largest (%u) solved in %d ticks, %d rooms\n", alive_count(server), server->bases[big].pieces, ticks + 1, rooms_used(server));
    CHECK(rooms_used(server) >= 6 + 2 + 1, "%d rooms", rooms_used(server));

    /* A door in one base is that base's business: the rooms of the others keep their slots and their air */
    const vec3 in_hall = v3(3, Y + 1, 3), in_other = v3_add(server->pieces[far_door].pos, v3(1.5f, 1, 2));
    room *hall_room = (room *)room_at(server, in_hall), *other_room = (room *)room_at(server, in_other);
    CHECK(hall_room && other_room && room_at(server, v3_add(server->pieces[door].pos, yaw_rotate(v3(1.5f, 1, 2), 0.6f))));
    if (hall_room && other_room) {
        hall_room->temperature = 33; other_room->temperature = 27;
        for (int k = 0; k < 2; k++) {
            sim *s = k ? server : alone;
            stand(s, s->pieces[door].pos.x + 1, Y, s->pieces[door].pos.z + 1);
            build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .a = (u32)door });
            CHECK(s->pieces[door].open);
        }
        tick(server);
        CHECK(!server->rooms_dirty, "a small base is mapped at once");
        CHECK(room_at(server, in_hall) == hall_room && room_at(server, in_other) == other_room && hall_room->temperature > 32.9f && other_room->temperature > 26.9f, "untouched");
        settle(alone);
        same_world(alone, server, "a door opened");
    }

    /* Pieces go while the hall is being solved: what is solved is the hall as it then is */
    for (int k = 0; k < 2; k++) {
        sim *s = k ? server : alone;
        for (int i = 0; i < 196; i++) if (i % 14 < 9) piece_destroy(s, (u32)i, NOBODY);          /* most of the foundations, in one go */
    }
    tick(server); tick(alone);
    CHECK(!build_settled(server, big));
    for (int k = 0; k < 2; k++) {
        sim *s = k ? server : alone;
        for (int i = 0; i < 196; i++) if (i % 14 >= 9 && i % 14 < 12 && s->pieces[i].used) piece_destroy(s, (u32)i, NOBODY);
    }
    settle(server); settle(alone);
    CHECK(alive_count(server) < 1500, "%d left", alive_count(server));
    printf("  after losing most of its foundations %d pieces are left, the same ones as alone\n", alive_count(server));
    same_world(alone, server, "after the fall");
    free_sim(alone); free_sim(server);
}

/* A base of 16,000 pieces and more is mapped over several ticks from a copy of its pieces. The rooms are the ones a
 * mapping in one go finds, also when the base changes while it is under way. */
static void test_big_base(void) {
    sim *alone = make_sim(flat), *server = make_sim(flat);
    sim_go_online(server);
    int door = -1;
    for (int k = 0; k < 2; k++) {
        sim *s = k ? server : alone;
        hall(s, v3(0, Y, 0), 36, 11, "concrete");
        door = house(s, v3(0, Y, -30), 0, 2, 2, 1, "wood");                                  /* near enough to be the same base */
    }
    const u16 base = server->pieces[0].base;
    CHECK(server->bases[base].pieces >= 16000 && server->pieces[door].base == base, "%u pieces", server->bases[base].pieces);
    settle(server); settle(alone);
    same_world(alone, server, "a big base");
    CHECK(rooms_used(server) == 12, "%d rooms", rooms_used(server));

    /* A door opens: the old rooms stand until the new ones are there, some ticks later */
    const vec3 inside = v3(3, Y + 1, 3);
    const room *before = room_at(server, inside);
    for (int k = 0; k < 2; k++) {
        sim *s = k ? server : alone;
        stand(s, s->pieces[door].pos.x + 1, Y, s->pieces[door].pos.z + 1);
        build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .a = (u32)door });
    }
    tick(server);
    CHECK(server->rooms_dirty && room_at(server, inside) == before && before && before->used, "under way, the old rooms answer");
    /* and a wall goes meanwhile */
    int wall = -1;
    for (int i = 0; i < server->piece_top && wall < 0; i++) if (server->pieces[i].used && C.pieces[server->pieces[i].def].shape == SHAPE_WALL && server->pieces[i].pos.y > Y + 20) wall = i;
    piece_destroy(server, (u32)wall, NOBODY); piece_destroy(alone, (u32)wall, NOBODY);
    const int ticks = settle(server);
    CHECK(ticks >= 3 && ticks < 60, "%d ticks", ticks);
    settle(alone);
    same_world(alone, server, "a big base that changed while it was mapped");
    printf("a base of %u pieces: its %d rooms mapped again within %d ticks of a door opening\n", server->bases[base].pieces, rooms_used(server), ticks + 1);
    free_sim(alone); free_sim(server);
}

/* Slots are searched from a hint: it is still the lowest free one that is taken */
static void test_slots(void) {
    sim *s = make_sim(flat);
    int at[8];
    for (int i = 0; i < 8; i++) CHECK((at[i] = put(s, i % 2 ? "chest" : "foundation_wood", v3(9 * (float)i, Y, 0), 0)) == i);
    const u16 chest = s->pieces[at[3]].device, bin = s->devices[chest].container;
    piece_destroy(s, (u32)at[5], NOBODY); piece_destroy(s, (u32)at[3], NOBODY); piece_destroy(s, (u32)at[6], NOBODY);
    tick(s);
    const int again = put(s, "chest", v3(100, Y, 0), 0);
    CHECK(again == 3 && s->pieces[again].device == chest && s->devices[chest].container == bin, "piece %d, device %d, container %d", again, s->pieces[again].device, s->devices[s->pieces[again].device].container);
    CHECK(put(s, "foundation_wood", v3(120, Y, 0), 0) == 5 && put(s, "foundation_wood", v3(140, Y, 0), 0) == 6 && put(s, "foundation_wood", v3(160, Y, 0), 0) == 8);
    /* Drops too, and the lists by place find what a search through all of them finds */
    rng r = rng_seed(4);
    for (int i = 0; i < 600; i++) drop_spawn(s, stack_make(&C, I_STEEL, 1 + (int)rng_below(&r, 3), (int)rng_below(&r, 90)), v3(rng_range(&r, -60, 60), Y + rng_range(&r, 0, 30), rng_range(&r, -60, 60)), v3(0, 0, 0));
    int used = 0;
    for (int i = 0; i < s->drop_top; i++) used += s->drops[i].used;
    CHECK(used > 300 && used <= 600 && s->drop_top <= 600, "%d drops below %d", used, s->drop_top);
    s->drops[7] = s->drops[90] = (drop){ .stack = EMPTY_STACK };
    s->drop_free = 0;
    drop_spawn(s, stack_make(&C, I_WOOD, 1, 50), v3(500, Y, 500), v3(0, 0, 0));
    CHECK(s->drops[7].used && s->drops[7].stack.item == I_WOOD && !s->drops[90].used);
    int missed = 0, wrong = 0;
    for (int k = 0; k < 300; k++) {
        const vec3 at_point = v3(rng_range(&r, -70, 70), Y + rng_range(&r, 0, 30), rng_range(&r, -70, 70));
        const float reach = rng_range(&r, 0.5f, 16);
        u16 list[1024];
        const int n = near_drops(s, at_point, reach, list, COUNT(list));
        if (n < 0) { wrong++; continue; }
        for (int i = 1; i < n; i++) wrong += list[i] <= list[i - 1];
        for (int i = 0; i < s->drop_top; i++) {
            if (!s->drops[i].used || v3_dist(s->drops[i].pos, at_point) > reach) continue;
            int found = 0;
            for (int j = 0; j < n; j++) found |= list[j] == i;
            missed += !found;
        }
    }
    CHECK(!missed && !wrong, "%d missed, %d wrong", missed, wrong);
    u16 few[4];
    CHECK(near_drops(s, v3(0, Y, 0), 16, few, 4) < 0 && near_drops(s, v3(0, Y, 0), 40, few, 4) < 0, "too many or too far: look at all");
    free_sim(s);
}

int main(void) {
    make_content();
    test_snap();
    test_wall_row();
    test_ground();
    test_costs();
    test_costs_from_chests();
    test_furniture_slides();
    test_far_side();
    test_removal_warns();
    test_house_and_collapse();
    test_spans();
    test_rooms();
    test_groups();
    test_big_base();
    test_slots();
    test_weather();
    test_speed();
    CHECK(play(0) == play(0) && play(0) == play(1));
    test_real_content();
    printf("build: %d failures\n", failures);
    return failures != 0;
}
