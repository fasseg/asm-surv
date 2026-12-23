/* Hard weather is a reason to do something about it, and what one does about it helps. Real content on flat ground, by day.
 * WEATHER_TABLE=1 prints every case. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

enum { OPEN, ROOFED, INDOORS };
typedef struct setup { const char *what; int place, fire; const char *worn[4]; } setup;
typedef struct course { float sign, hurt, dead, at120, at240, toxins; } course;       /* seconds until the screen shows it, a tenth of the health is gone, the end */

static u32 put(sim *s, driver *d, const char *id, vec3 pos, float yaw) {
    s->players[0].body.pos = v3_add(pos, v3(2.4f, 0.05f, 2.4f)); s->players[0].body.vel = v3(0, 0, 0);
    order(d, 0, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .yaw = yaw, .slots = NO_SLOTS });
    tick(s, d);
    u32 index = NONE32;
    CHECK(saw(s, EV_PIECE_PLACED, 0, &index), "%s: %s", id, told(s, 0));
    return index;
}

static course endure(weather_kind kind, double day, biome where, const setup *u) {
    sim *s = world_flat(5);
    driver d = { .r = rng_seed(1) };
    float density[MAX_CREATURE_DEFS];
    for (int i = 0; i < C.creature_count; i++) { density[i] = C.creatures[i].density; C.creatures[i].density = 0; }
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = (u8)where;
    s->layout->poi_count = s->layout->node_count = s->layout->loot_count = 0;
    s->time = (day + 0.1) * DAY_SECONDS;                       /* about ten in the morning */
    player *const p = &s->players[0];
    p->cheats.build_free = p->cheats.god = 1;
    const vec3 o = ground_at(s, 0, 0), f = v3_add(o, v3(0, 0.3f, 0));
    if (u->place) {
        put(s, &d, "foundation_wood", f, 0); put(s, &d, "foundation_wood", v3_add(f, v3(3, 0, 0)), 0);
        for (int i = 0; i < 2; i++) for (int side = -1; side <= 1; side += 2) if (u->place == INDOORS || side < 0) put(s, &d, "wall_wood", v3_add(f, v3(3.0f * (float)i, 0, 1.5f * (float)side)), 0);
        if (u->place == INDOORS) for (int side = 0; side < 2; side++) put(s, &d, "wall_wood", v3_add(f, v3(side ? 4.5f : -1.5f, 0, 0)), PI_F / 2);
        for (int i = 0; i < 2; i++) put(s, &d, "floor_wood", v3_add(f, v3(3.0f * (float)i, 3, 0)), 0);
    }
    u32 fire = NONE32;
    if (u->fire) fire = put(s, &d, "campfire", v3_add(u->place ? f : o, v3(3, 0, 0)), 0);
    for (int i = 0; i < 4; i++) if (u->worn[i]) p->worn[C.items[item_of(u->worn[i])].wear] = stack_make(&C, item_of(u->worn[i]), 1, 50);
    p->body.pos = v3_add(u->place ? f : o, v3(1.2f, 0.05f, 0)); p->body.vel = v3(0, 0, 0);
    p->cheats.god = 0;
    p->life = (survival){ .health = 100, .stamina = 100, .food = 90, .water = 90, .body_temp = 37 };
    weather_force(&s->weather, kind, 480);
    course c = { 999, 999, 999, 0, 0, 0 };
    for (int t = 0; t < 420 * SIM_HZ && !p->life.dead; t++) {
        if (fire != NONE32) s->containers[s->devices[s->pieces[fire].device].container].slot[0] = stack_make(&C, item_of("log"), 5, 50);
        tick(s, &d);
        const survival *l = &p->life;
        const float now = (float)t * SIM_DT;
        if (c.sign > 900 && (l->body_temp < 35.6f || l->toxicity > 4)) c.sign = now;       /* as hud.c shows it */
        if (c.hurt > 900 && l->health < 90) c.hurt = now;
        if (t == 120 * SIM_HZ) c.at120 = l->health;
        if (t == 240 * SIM_HZ) c.at240 = l->health;
        c.toxins = maxf(c.toxins, l->toxicity);
    }
    if (p->life.dead) c.dead = (float)(s->tick) * SIM_DT;
    if (getenv("WEATHER_TABLE")) printf("%-10s day %4.0f %-28s air %5.1f body %4.1f | sign %4.0f s, -10 health %4.0f s, dead %4.0f s | health at 2 min %3.0f, at 4 min %3.0f, toxins up to %3.0f\n", weather_names[kind], day + 1, u->what,
        (double)p->life.air_temp, (double)p->life.body_temp, (double)c.sign, (double)c.hurt, (double)c.dead, (double)c.at120, (double)c.at240, (double)c.toxins);
    for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = density[i];
    sim_destroy(s);
    return c;
}

#define FUR { "hood_fur", "coat_fur", "trousers_hide", "boots_hide" }
static const setup bare = { .what = "nothing" }, roof = { .what = "a roof", .place = ROOFED }, indoors = { .what = "a closed hut", .place = INDOORS }, hearth = { .what = "a hut with a fire", .place = INDOORS, .fire = 1 },
    campfire = { .what = "a fire in the open", .fire = 1 }, fur = { .what = "fur", .worn = FUR }, mask = { .what = "dust mask", .worn = { "dust_mask" } }, filter = { .what = "gas mask, dust coat", .worn = { "gasmask", "coat_dust" } },
    rain = { .what = "rain coat, rubber boots", .worn = { "coat_rain", "boots_rubber" } }, sealed = { .what = "the same and gas mask", .worn = { "coat_rain", "boots_rubber", "gasmask" } };

/* Out in it with nothing on: seen within a minute and a half, felt within two and a half, dead after some more */
static course harsh(weather_kind kind, double day, biome where) {
    const course c = endure(kind, day, where, &bare);
    CHECK(c.sign < 90, "%s: no sign for %.0f s", weather_names[kind], (double)c.sign);
    CHECK(c.hurt > 45 && c.hurt < 150, "%s: hurts after %.0f s", weather_names[kind], (double)c.hurt);
    CHECK(c.dead > 170 && c.dead < 360, "%s: kills after %.0f s", weather_names[kind], (double)c.dead);
    return c;
}
/* At least this much health is left after two and after four minutes */
static void safe(weather_kind kind, double day, biome where, const setup *u, float two, float four) {
    const course c = endure(kind, day, where, u);
    CHECK(c.at120 >= two && c.at240 >= four, "%s, %s: health %.0f after 2 minutes, %.0f after 4", weather_names[kind], u->what, (double)c.at120, (double)c.at240);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    harsh(WEATHER_BLIZZARD, 1, BIOME_FOREST);
    harsh(WEATHER_BLIZZARD, 20, BIOME_FOREST);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &roof, 98, 90);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &indoors, 98, 90);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &hearth, 99, 99);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &campfire, 99, 99);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &fur, 99, 99);
    safe(WEATHER_BLIZZARD, 20, BIOME_FOREST, &fur, 99, 90);
    safe(WEATHER_BLIZZARD, 20, BIOME_FOREST, &hearth, 99, 95);
    safe(WEATHER_BLIZZARD, 20, BIOME_FOREST, &campfire, 97, 75);
    harsh(WEATHER_ACID_RAIN, 13, BIOME_FOREST);
    safe(WEATHER_ACID_RAIN, 13, BIOME_FOREST, &roof, 99, 99);
    safe(WEATHER_ACID_RAIN, 13, BIOME_FOREST, &indoors, 99, 99);
    safe(WEATHER_ACID_RAIN, 13, BIOME_FOREST, &rain, 80, 50);
    safe(WEATHER_ACID_RAIN, 13, BIOME_FOREST, &sealed, 80, 55);
    CHECK(endure(WEATHER_ACID_RAIN, 13, BIOME_FOREST, &indoors).toxins < 4, "acid gets into a closed hut");
    harsh(WEATHER_DUST_STORM, 7, BIOME_DESERT);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &roof, 99, 99);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &indoors, 99, 99);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &mask, 75, 25);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &filter, 88, 65);
    if (g_fails) { printf("weather: %d failures\n", g_fails); return 1; }
    puts("weather: ok");
    return 0;
}
