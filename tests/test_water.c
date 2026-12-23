/* Water from a pond: a new player makes something to carry it in, fills it from the bank and boils it at a fire */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

static sim *s;
static driver D = { 0 };
static int has(const char *id) { return slots_count(s->players[0].bag, BAG_SLOTS, item_of(id)); }
static void run(float seconds) { for (int t = 0; t < (int)(seconds * SIM_HZ); t++) { tick(s, &D); s->players[0].life.health = 100; } }
static void look(float yaw, float pitch) { D.in[0] = (sim_input){ .yaw = yaw, .pitch = pitch }; tick(s, &D); }
static void press_e(void) { order(&D, 0, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS }); tick(s, &D); }

/* The height of a pond whose bank runs along x = 0 */
static void pond(float bank, float floor) {
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        const float wx = ((float)x - TERRAIN_N / 2.0f) * (2 * WORLD_HALF / (float)(TERRAIN_N - 1));
        s->ground->height[z * TERRAIN_N + x] = wx < 0 ? SEA_LEVEL + bank : SEA_LEVEL + floor;
    }
}
static void look_at(u32 it) {
    const phys_body *const b = phys_get(s->phys, s->pieces[it].body);
    const vec3 to = v3_sub(v3_add(b->pos, yaw_rotate(b->boxes[0].center, b->yaw)), player_eye(s, 0));
    look(atan2f(-to.x, -to.z), atan2f(to.y, hypotf(to.x, to.z)));
}
static int aims_at(u32 it) { return s->players[0].target.kind == BODY_PIECE && s->players[0].target.index == it; }

/* Whatever can be put into water from the bank can be named, linked and taken away from the same spot, though E reaches less far */
static void test_built(float floor) {
    player *const p = &s->players[0];
    pond(0.5f, floor);
    float edge = -8;
    while (terrain_height(s->ground, edge + 0.1f, 0) > SEA_LEVEL + 0.3f) edge += 0.1f;
    put_player(s, 0, edge, 0);
    p->cheats.build_free = 1;
    p->life.water = 50;
    int built = 0, far_ = 0;
    for (int def = 0; def < C.piece_count; def++) for (int k = 0; k < 6 && C.pieces[def].device != DEVICE_CLIMATE_CORE; k++) {
        look(-PI_F / 2, -0.45f - 0.12f * (float)k);
        placement at;
        build_snap(s, 0, def, player_eye(s, 0), look_dir(p->yaw, p->pitch), 0, &at);
        if (!at.ok || at.pos.y > SEA_LEVEL) continue;
        order(&D, 0, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)def, .pos = at.pos, .yaw = at.yaw, .slots = NO_SLOTS });
        tick(s, &D);
        u32 it = NONE32;
        if (!saw(s, EV_PIECE_PLACED, 0, &it)) { CHECK(0, "%s: %s", C.pieces[def].id, told(s, 0)); continue; }
        look_at(it);                                      /* it may have made room for the bank */
        CHECK(aims_at(it), "%s at %.1f m cannot be looked at", C.pieces[def].id, (double)piece_reach(s, 0, it));
        built++; far_ += target_far(&p->target);
        order(&D, 0, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = it, .slots = NO_SLOTS });
        tick(s, &D);
        CHECK(!s->pieces[it].used, "%s cannot be removed: %s", C.pieces[def].id, told(s, 0));
    }
    CHECK(built > 40 && far_ > 20, "%d built in water, %d of them out of the hands' reach", built, far_);

    /* A pump in deeper water: linked from the bank, E there still drinks, and who swims to it can use it */
    look(-PI_F / 2, floor < -2 ? -0.62f : -0.5f);
    const u32 pump = build_looking(s, &D, 0, "water_pump", s->players[0].target.pos);
    const u32 tank = build_looking(s, &D, 0, "water_tank", v3(edge - 2.5f, terrain_height(s->ground, edge - 2.5f, 1), 1));
    if (pump == NONE32 || tank == NONE32) { CHECK(0, "no pump, no tank"); return; }
    look_at(pump);
    CHECK(aims_at(pump) && target_far(&p->target), "the pump is near enough to use, that shows nothing");
    order(&D, 0, (sim_cmd){ .kind = CMD_LINK, .a = s->pieces[tank].device, .b = s->pieces[pump].device, .n = LINK_WATER, .slots = NO_SLOTS });
    tick(s, &D);
    CHECK(network_info(s, s->pieces[pump].device, LINK_WATER).devices == 2, "not linked: %s", told(s, 0));
    const float water = p->life.water;
    const int on = s->pieces[pump].on;
    p->bag[p->hotbar] = EMPTY_STACK;
    press_e();
    CHECK(p->open_device == NONE32 && s->pieces[pump].on == on, "used from too far away");
    if (water_ahead(s, 0, 0) != WATER_NONE) CHECK(p->life.water > water, "E past the pump drinks no more");
    p->body.pos = v3_add(s->pieces[pump].pos, v3(-1.5f, 0.2f, 0)); p->body.vel = v3(0, 0, 0);
    look_at(pump);
    CHECK(aims_at(pump) && !target_far(&p->target), "no use for who swims to it");
    order(&D, 0, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = pump, .slots = NO_SLOTS }); tick(s, &D);
    order(&D, 0, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = tank, .slots = NO_SLOTS }); tick(s, &D);
    CHECK(!s->pieces[pump].used, "%s", told(s, 0));
    p->cheats.build_free = 0;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    s = world_flat(3);
    s->cheats.no_weather = 1;
    s->layout->node_count = s->layout->loot_count = s->layout->poi_count = 0;
    /* A bank half a metre above a pond three metres deep: from up there its floor is out of reach */
    pond(0.5f, -3);
    player *const p = &s->players[0];
    float edge = -8;                                         /* the last spot that is dry */
    while (terrain_height(s->ground, edge + 0.1f, 0) > SEA_LEVEL + 0.3f) edge += 0.1f;
    put_player(s, 0, edge, 0);
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    p->life.water = 50;

    look(-PI_F / 2, -1.0f);
    CHECK(!p->in_water && water_ahead(s, 0, 0) == WATER_FRESH, "no water to be seen from the bank");
    CHECK(p->target.kind != BODY_TERRAIN || p->target.pos.y > SEA_LEVEL, "the floor is within reach, that shows nothing");
    press_e();
    CHECK(p->life.water > 60 && has("dirty_water") == 0, "E with an empty hand drinks: %.0f", (double)p->life.water);

    /* What lies around is enough for a water bag */
    player_give(s, 0, stack_make(&C, item_of("fiber"), 16, 50));
    player_give(s, 0, stack_make(&C, item_of("stick"), 8, 50));
    player_give(s, 0, stack_make(&C, item_of("stone"), 5, 50));
    const int r = content_find_recipe(&C, "water_bag");
    CHECK(r >= 0 && C.recipes[r].research == NONE16 && C.recipes[r].station == STATION_HAND, "a water bag needs more than hands");
    order(&D, 0, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)r, .b = NONE32, .n = 1, .slots = NO_SLOTS });
    run(12);
    CHECK(has("water_bag") == 1, "%d bags: %s", has("water_bag"), told(s, 0));
    u32 slot = 0;
    while (slot < BAG_SLOTS && (stack_empty(&p->bag[slot]) || p->bag[slot].item != item_of("water_bag"))) slot++;
    if (slot != 0) { const item_stack was = p->bag[0]; p->bag[0] = p->bag[slot]; p->bag[slot] = was; }
    p->hotbar = 0;

    const float water = p->life.water;
    look(-PI_F / 2, -1.0f);
    press_e();
    CHECK(has("dirty_water") == 4 && p->life.water <= water, "filled: %d", has("dirty_water"));
    press_e();
    CHECK(has("dirty_water") == 4 && !strcmp(told(s, 0), "It is full"), "%d in one bag", has("dirty_water"));
    look(PI_F / 2, -1.0f);
    CHECK(water_ahead(s, 0, 0) == WATER_NONE, "water on dry land");
    press_e();
    CHECK(has("dirty_water") == 4);
    look(-PI_F / 2, -1.0f);
    CHECK(water_ahead(s, 0, 0) == WATER_FRESH);
    test_built(-3);
    test_built(-1.2f);
    put_player(s, 0, edge, 0);
    look(-PI_F / 2, -1.0f);
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = BIOME_COAST;
    slots_take(p->bag, BAG_SLOTS, item_of("dirty_water"), 4);
    press_e();
    CHECK(water_ahead(s, 0, 0) == WATER_SALT && !has("dirty_water"), "sea water in the bag");
    sim_destroy(s);
    if (g_fails) { printf("water: %d failures\n", g_fails); return 1; }
    puts("water: ok");
    return 0;
}
