#include "sim_fixture.h"

/* Only the body runs, on its own clock, so a day takes a moment. */
static void live(sim *s, float seconds) {
    for (int i = 0; i < (int)(seconds * SIM_HZ) && !s->players[0].life.dead; i++) {
        s->event_count = 0;
        survival_tick(s);
        s->time += SIM_DT;
        s->tick++;
    }
}

static double evening(void) { /* the first time it is 18:00 */
    double t = 0;
    while (day_fraction(t) < 0.75f || day_fraction(t) > 0.76f) t += 5;
    return t;
}

typedef struct night { float health, coldest; } night;

static night spend_night(int clothes, int fire) {
    sim *s = fixture_sim(3);
    s->time = evening();
    weather_force(&s->weather, WEATHER_CLEAR, 1e6f);
    if (clothes) s->players[0].worn[WEAR_TORSO] = stack_make(&g_c, I_COAT, 1, 60);
    if (fire) s->devices[fixture_place(s, P_FIRE, v3_add(s->players[0].body.pos, v3(1.5f, 0, 0)))].temperature = 450;
    night n = { 100, 37 };
    for (int i = 0; i < 720 && !s->players[0].life.dead; i++) {
        live(s, 1);
        n.coldest = minf(n.coldest, s->players[0].life.body_temp);
        n.health = minf(n.health, s->players[0].life.health);
    }
    printf("night, clothes %d fire %d: coldest %.1f C, lowest health %.0f, air %.1f C\n", clothes, fire, n.coldest, n.health, s->players[0].life.air_temp);
    sim_destroy(s);
    return n;
}

static void test_cold(void) {
    const night naked = spend_night(0, 0), warm = spend_night(0, 1), dressed = spend_night(1, 0);
    CHECK(naked.coldest < warm.coldest - 0.5f && naked.coldest < dressed.coldest);
    CHECK(naked.health < 100 && naked.health > 0); /* a threat, not a sentence */
    CHECK(warm.health > 85 && dressed.health > 85);
}

static void test_hunger(void) {
    sim *s = fixture_sim(4);
    survival *l = &s->players[0].life;
    /* Warm clothes and mild air: hunger alone */
    s->time = evening() - DAY_SECONDS * 0.25;
    s->players[0].worn[WEAR_TORSO] = stack_make(&g_c, I_COAT, 1, 100);
    l->food = l->water = 100;
    float dry = 0, empty = 0, died = 0;
    for (int i = 0; i < 12000 && !died; i++) {
        live(s, 1);
        l->body_temp = 37;
        if (!dry && l->water <= 0) dry = (float)i;
        if (dry && !empty) l->water = maxf(l->water, 30);
        if (!empty && l->food <= 0) empty = (float)i;
        if (empty) l->water = 30;
        if (l->dead) died = (float)i;
    }
    printf("water lasts %.2f days, food %.2f days, starving takes %.0f s\n", dry / DAY_SECONDS, empty / DAY_SECONDS, died - empty);
    CHECK(dry > 0.8f * DAY_SECONDS && dry < 1.1f * DAY_SECONDS);
    CHECK(empty > 1.7f * DAY_SECONDS && empty < 2.2f * DAY_SECONDS);
    CHECK(died - empty > 300 && died - empty < 1800);
    sim_destroy(s);
}

static void test_wounds(void) {
    sim *s = fixture_sim(5);
    survival *l = &s->players[0].life;
    const vec3 from = v3(0, 0, 0);
    player_damage(s, 0, 20, DMG_SLASH, from, NOBODY);
    CHECK(fabsf(l->health - 80) < 0.01f);
    s->players[0].worn[WEAR_TORSO] = stack_make(&g_c, I_COAT, 1, 50);
    const u16 before = s->players[0].worn[WEAR_TORSO].durability;
    player_damage(s, 0, 20, DMG_SLASH, from, NOBODY);
    CHECK(l->health > 62 && l->health < 70 && s->players[0].worn[WEAR_TORSO].durability < before);
    l->bleeding = 60;
    const float health = l->health;
    live(s, 10);
    CHECK(l->health < health - 5 && l->bleeding < 60);
    l->bleeding = 0; l->food = l->water = 80;
    const float low = l->health;
    live(s, 60);
    CHECK(l->health > low + 5);
    s->players[0].cheats.god = 1;
    player_damage(s, 0, 1000, DMG_BULLET, from, NOBODY);
    CHECK(!l->dead);
    s->players[0].cheats.god = 0;

    /* Eating */
    s->players[0].bag[3] = stack_make(&g_c, I_APPLE, 2, 50);
    l->food = 10;
    CHECK(consume_item(s, 0, 3) && l->food == 30 && s->players[0].bag[3].count == 1);
    l->food = 100;
    CHECK(!consume_item(s, 0, 3));

    /* A mask keeps poison out until its filter is used up. Out in the marsh, not at the camp, where the air is clean */
    s->layout->poi_count = 0;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = BIOME_MARSH;
    s->weather.acid = 1;
    l->toxicity = 0; l->health = 100;
    live(s, 60);
    const float open = l->toxicity;
    l->toxicity = 0; l->health = 100;
    s->players[0].worn[WEAR_FACE] = stack_make(&g_c, I_MASK, 1, 50);
    live(s, 60);
    printf("acid marsh toxicity after a minute: %.1f, with mask %.1f, filter %d\n", open, l->toxicity, s->players[0].worn[WEAR_FACE].durability);
    CHECK(open > 1 && l->toxicity < open * 0.7f && s->players[0].worn[WEAR_FACE].durability < 55);
    sim_destroy(s);
}

static void test_death(void) {
    sim *s = fixture_sim(6);
    clear_bag(s);
    for (int i = 0; i < BAG_SLOTS; i++) s->players[0].bag[i] = stack_make(&g_c, I_BLADE, 1 + i % 5, i);
    s->players[0].worn[WEAR_TORSO] = stack_make(&g_c, I_COAT, 1, 50);
    player_damage(s, 0, 500, DMG_BLUNT, v3(0, 0, 0), NOBODY);
    CHECK(s->players[0].life.dead && s->players[0].stats.deaths == 1);
    int stacks = 0, boxes = 0;
    for (int i = s->layout->loot_count; i < s->container_top; i++) {
        if (!s->containers[i].used || s->containers[i].kind != 2) continue;
        boxes++;
        for (int k = 0; k < s->containers[i].slots; k++) stacks += !stack_empty(&s->containers[i].slot[k]);
    }
    CHECK(boxes == 2 && stacks == BAG_SLOTS + 1 && have(s, I_BLADE) == 0);
    player_respawn(s, 0);
    CHECK(!s->players[0].life.dead && s->players[0].life.health > 0 && v3_dist(s->players[0].body.pos, s->players[0].spawn) < 0.1f);
    const u32 bed = s->devices[fixture_place(s, P_BED, v3_add(s->players[0].spawn, v3(30, 0, 0)))].piece;
    s->players[0].bed_piece = bed;
    player_damage(s, 0, 500, DMG_BLUNT, v3(0, 0, 0), NOBODY);
    player_respawn(s, 0);
    CHECK(v3_dist(s->players[0].body.pos, s->pieces[bed].pos) < 1);

    /* Sleep: only at night, and until morning */
    s->players[0].worn[WEAR_TORSO] = stack_make(&g_c, I_COAT, 1, 100);
    s->time = evening() - DAY_SECONDS * 0.25;
    player_command(s, 0, &(sim_cmd){ .kind = CMD_SLEEP });
    CHECK(!s->players[0].life.sleeping);
    s->time = evening() + DAY_SECONDS * 0.05;
    weather_force(&s->weather, WEATHER_CLEAR, 1e6f);
    s->devices[fixture_place(s, P_FIRE, v3_add(s->players[0].body.pos, v3(1.5f, 0, 0)))].temperature = 450;
    s->players[0].life.food = s->players[0].life.water = 90;
    player_command(s, 0, &(sim_cmd){ .kind = CMD_SLEEP });
    CHECK(s->players[0].life.sleeping);
    int ticks = 0;
    for (; s->players[0].life.sleeping && ticks < 5000; ticks++) { survival_tick(s); s->time += SIM_DT * SLEEP_RATE; }
    CHECK(day_fraction(s->time) > 0.26f && day_fraction(s->time) < 0.3f && ticks < 30 * SIM_HZ);
    sim_destroy(s);
}

static void test_spoilage(void) {
    sim *s = fixture_sim(7);
    clear_bag(s);
    s->players[0].bag[0] = stack_make(&g_c, I_APPLE, 4, 50);
    const u64 day = (u64)(DAY_SECONDS * SIM_HZ);
    for (s->tick = 0; s->tick < day / 2; s->tick += 600) items_tick(s);
    CHECK(s->players[0].bag[0].item == I_APPLE && abs(s->players[0].bag[0].durability - 500) < 12);
    /* Fresh ones on top make the whole pile fresher */
    player_give(s, 0, stack_make(&g_c, I_APPLE, 4, 50));
    CHECK(s->players[0].bag[0].count == 8 && abs(s->players[0].bag[0].durability - 750) < 12);
    for (; s->tick < day * 3 / 2; s->tick += 600) items_tick(s);
    CHECK(s->players[0].bag[0].item == I_MOLD && s->players[0].bag[0].count == 8);
    sim_destroy(s);
}

int main(void) {
    fixture_content();
    test_cold();
    test_hunger();
    test_wounds();
    test_death();
    test_spoilage();
    printf("survival: %s\n", g_failed ? "FAILED" : "ok");
    return g_failed != 0;
}
