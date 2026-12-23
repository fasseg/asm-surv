/* Hard weather is a reason to do something about it, and what one does about it helps. Real content on flat ground, by day.
 * WEATHER_TABLE=1 prints every case. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

enum { OPEN, ROOFED, LEAN, INDOORS, SHADOW };
typedef struct setup { const char *what; int place, fire; const char *worn[4]; int sips, wade; } setup;     /* sips: a flask of clean water a minute. wade: into the pond for ten seconds of every sixty */
typedef struct course { float sign, hurt, dead, at120, at240, toxins, water; } course;       /* seconds until the screen shows it, a tenth of the health is gone, the end */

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
    s->time = (day + (kind == WEATHER_HEAT_WAVE || kind == WEATHER_CLEAR ? 0.17 : 0.1)) * DAY_SECONDS;      /* about ten in the morning, heat from noon on */
    if (day != floor(day)) s->time = day * DAY_SECONDS;
    player *const p = &s->players[0];
    p->cheats.build_free = p->cheats.god = 1;
    const vec3 o = ground_at(s, 0, 0), f = v3_add(o, v3(0, 0.3f, 0));
    if (u->place == SHADOW) {                                  /* a rock as tall as a house on the sunny side, nothing overhead */
        static const box rock = { { 0, 10, 0 }, { 30, 10, 1 } };
        const vec3 sun = sun_direction((day + 0.3) * DAY_SECONDS);
        phys_add(s->phys, BODY_PROP, 0, v3_add(o, v3(1.2f, 0, sun.z > 0 ? 3.0f : -3.0f)), 0, 1, &rock, 1);
    } else if (u->place) {
        put(s, &d, "foundation_wood", f, 0); put(s, &d, "foundation_wood", v3_add(f, v3(3, 0, 0)), 0);
        for (int i = 0; i < 2; i++) for (int side = -1; side <= 1; side += 2) if (u->place != ROOFED || side < 0) put(s, &d, "wall_wood", v3_add(f, v3(3.0f * (float)i, 0, 1.5f * (float)side)), 0);
        if (u->place != ROOFED) for (int side = 0; side < (u->place == LEAN ? 1 : 2); side++) put(s, &d, "wall_wood", v3_add(f, v3(side ? 4.5f : -1.5f, 0, 0)), PI_F / 2);
        for (int i = 0; i < 2; i++) put(s, &d, "floor_wood", v3_add(f, v3(3.0f * (float)i, 3, 0)), 0);
    }
    u32 fire = NONE32;
    if (u->fire) fire = put(s, &d, "campfire", v3_add(u->place && u->place != SHADOW ? f : o, v3(3, 0, 0)), 0);
    for (int i = 0; i < 4; i++) if (u->worn[i]) p->worn[C.items[item_of(u->worn[i])].wear] = stack_make(&C, item_of(u->worn[i]), 1, 50);
    p->body.pos = v3_add(u->place && u->place != SHADOW ? f : o, v3(1.2f, 0.05f, 0)); p->body.vel = v3(0, 0, 0);
    p->cheats.god = 0;
    p->life = (survival){ .health = 100, .stamina = 100, .food = 90, .water = 90, .body_temp = 37 };
    weather_force(&s->weather, kind, 480);
    course c = { 999, 999, 999, 0, 0, 0, 0 };
    for (int t = 0; t < 420 * SIM_HZ && !p->life.dead; t++) {
        if (fire != NONE32) s->containers[s->devices[s->pieces[fire].device].container].slot[0] = stack_make(&C, item_of("log"), 5, 50);
        if (u->sips && t % (60 * SIM_HZ) == 59 * SIM_HZ) { p->bag[0] = stack_make(&C, item_of("clean_water"), 1, 50); order(&d, 0, (sim_cmd){ .kind = CMD_USE_ITEM, .a = 0, .slots = NO_SLOTS }); }
        if (u->wade && t % (60 * SIM_HZ) < 10 * SIM_HZ && t > 60 * SIM_HZ) p->life.wetness = minf(p->life.wetness + 40 * SIM_DT, 100);
        tick(s, &d);
        const survival *l = &p->life;
        const float now = (float)t * SIM_DT;
        if (c.sign > 900 && (l->body_temp < 35.6f || l->body_temp > 38.4f || l->toxicity > 4)) c.sign = now;       /* as hud.c shows it */
        if (c.hurt > 900 && l->health < 90) c.hurt = now;
        if (t == 120 * SIM_HZ) c.at120 = l->health;
        if (t == 240 * SIM_HZ) c.at240 = l->health;
        c.toxins = maxf(c.toxins, l->toxicity);
        if (t == 240 * SIM_HZ) c.water = l->water;
    }
    if (p->life.dead) c.dead = (float)(s->tick) * SIM_DT;
    if (getenv("WEATHER_TABLE")) printf("%-10s day %4.0f %-28s air %5.1f body %4.1f | sign %4.0f s, -10 health %4.0f s, dead %4.0f s | health at 2 min %3.0f, at 4 min %3.0f, toxins up to %3.0f, water at 4 min %3.0f\n", weather_names[kind], day + 1, u->what,
        (double)p->life.air_temp, (double)p->life.body_temp, (double)c.sign, (double)c.hurt, (double)c.dead, (double)c.at120, (double)c.at240, (double)c.toxins, (double)c.water);
    for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = density[i];
    sim_destroy(s);
    return c;
}

#define FUR { "hood_fur", "coat_fur", "trousers_hide", "boots_hide" }
static const setup bare = { .what = "nothing" }, roof = { .what = "a roof", .place = ROOFED }, lean = { .what = "a hut open on one side", .place = LEAN }, indoors = { .what = "a closed hut", .place = INDOORS }, hearth = { .what = "a hut with a fire", .place = INDOORS, .fire = 1 },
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
    /* A roof alone keeps off a part of it, a roof with walls on three sides nearly all */
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &roof, 98, 70);
    safe(WEATHER_BLIZZARD, 1, BIOME_FOREST, &lean, 98, 90);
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
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &roof, 95, 85);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &lean, 99, 99);
    CHECK(endure(WEATHER_DUST_STORM, 7, BIOME_DESERT, &roof).toxins > 50 && endure(WEATHER_DUST_STORM, 7, BIOME_DESERT, &lean).toxins < 4, "dust blows in under a roof without walls");
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &indoors, 99, 99);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &mask, 75, 25);
    safe(WEATHER_DUST_STORM, 7, BIOME_DESERT, &filter, 88, 65);
#define LIGHT { "hood_fiber", "tunic_fiber", "trousers_fiber", "sandals" }
    static const setup light = { .what = "fibre clothes", .worn = LIGHT }, light_sips = { .what = "fibre clothes, water", .worn = LIGHT, .sips = 1 }, sips = { .what = "water to drink", .sips = 1 }, wade = { .what = "into the water", .wade = 1 },
        shade_light = { .what = "fibre clothes, a roof", .worn = LIGHT, .place = ROOFED, .sips = 1 }, dust = { .what = "dust coat", .worn = { "coat_dust" } }, cooled = { .what = "cooling suit", .worn = { "suit_cooling" } }, shade_sips = { .what = "a roof, water", .place = ROOFED, .sips = 1 }, shadow = { .what = "the shadow of a rock", .place = SHADOW };
    /* The desert at noon in a heat wave: as deadly as a blizzard, and thirst comes with it */
    const course heat = harsh(WEATHER_HEAT_WAVE, 7, BIOME_DESERT), drier = endure(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, &light);
    CHECK(heat.water < 35 && drier.water > heat.water + 20, "water left after four minutes: %.0f, in light clothes %.0f", (double)heat.water, (double)drier.water);
    const setup *const helps[] = { &roof, &shadow, &indoors, &light, &light_sips, &shade_light, &shade_sips, &cooled };
    for (size_t i = 0; i < COUNT(helps); i++) safe(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, helps[i], 99, 99);
    safe(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, &sips, 95, 75);
    safe(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, &wade, 98, 88);
    safe(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, &dust, 98, 90);
    CHECK(endure(WEATHER_HEAT_WAVE, 7, BIOME_DESERT, &fur).dead < 240, "fur in the desert");
    CHECK(endure(WEATHER_HEAT_WAVE, 7.6, BIOME_DESERT, &bare).sign > 900, "hot at night");
    /* A forest is warm in a heat wave, no more. An ordinary day in the desert's hot season wants a roof or light clothes, in the first season neither */
    safe(WEATHER_HEAT_WAVE, 7, BIOME_FOREST, &bare, 99, 97);
    safe(WEATHER_CLEAR, 7, BIOME_DESERT, &bare, 95, 70);
    safe(WEATHER_CLEAR, 7, BIOME_DESERT, &roof, 99, 99);
    safe(WEATHER_CLEAR, 7, BIOME_DESERT, &light, 99, 99);
    CHECK(endure(WEATHER_CLEAR, 1, BIOME_DESERT, &bare).sign > 900 && endure(WEATHER_CLEAR, 7, BIOME_FOREST, &bare).sign > 900, "an ordinary day is too hot");
    if (g_fails) { printf("weather: %d failures\n", g_fails); return 1; }
    puts("weather: ok");
    return 0;
}
