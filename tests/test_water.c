/* Water from a pond: a new player makes something to carry it in, fills it from the bank and boils it at a fire */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

static sim *s;
static driver D = { 0 };
static int has(const char *id) { return slots_count(s->players[0].bag, BAG_SLOTS, item_of(id)); }
static void run(float seconds) { for (int t = 0; t < (int)(seconds * SIM_HZ); t++) { tick(s, &D); s->players[0].life.health = 100; } }
static void look(float yaw, float pitch) { D.in[0] = (sim_input){ .yaw = yaw, .pitch = pitch }; tick(s, &D); }
static void press_e(void) { order(&D, 0, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS }); tick(s, &D); }

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    s = world_flat(3);
    s->cheats.no_weather = 1;
    s->layout->node_count = s->layout->loot_count = s->layout->poi_count = 0;
    /* A bank half a metre above a pond three metres deep: from up there its floor is out of reach */
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        const float wx = ((float)x - TERRAIN_N / 2.0f) * (2 * WORLD_HALF / (float)(TERRAIN_N - 1));
        s->ground->height[z * TERRAIN_N + x] = wx < 0 ? SEA_LEVEL + 0.5f : SEA_LEVEL - 3;
    }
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
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = BIOME_COAST;
    slots_take(p->bag, BAG_SLOTS, item_of("dirty_water"), 4);
    press_e();
    CHECK(water_ahead(s, 0, 0) == WATER_SALT && !has("dirty_water"), "sea water in the bag");
    sim_destroy(s);
    if (g_fails) { printf("water: %d failures\n", g_fails); return 1; }
    puts("water: ok");
    return 0;
}
