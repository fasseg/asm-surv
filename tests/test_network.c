#include "base_fixture.h"

#define G 10.0f

static int count_items(const sim *s, int item) {
    int n = 0;
    for (int i = 0; i < s->container_top; i++) if (s->containers[i].used) n += slots_count(s->containers[i].slot, s->containers[i].slots, item);
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used && s->drops[i].stack.item == item) n += s->drops[i].stack.count;
    return n;
}
static container *bin_of(sim *s, int piece_index) { return &s->containers[dev(s, piece_index)->container]; }
static void toggle(sim *s, int piece_index) { network_command(s, 0, &(sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .a = id_of(s, piece_index) }); }

/* Runs and adds up made, used and stored energy from what the network reports. */
static double run_balance(sim *s, int probe, float seconds, double *made, double *used) {
    const float before = network_info(s, id_of(s, probe), LINK_POWER).stored;
    *made = *used = 0;
    for (int i = 0; i < (int)(seconds * 10); i++) {
        for (int k = 0; k < 6; k++) {
            tick(s);
            if (s->tick % 6 != 1) continue;
            const net_info n = network_info(s, id_of(s, probe), LINK_POWER);
            *made += (double)n.made * 0.1 / 60; *used += (double)n.used * 0.1 / 60;
        }
    }
    return (double)(network_info(s, id_of(s, probe), LINK_POWER).stored - before);
}

static void test_day_night(void) {
    sim *s = make_sim(flat);
    const int sun = put(s, "solar", v3(0, G, 0), 0), cell = put(s, "battery", v3(3, G, 0), 0), lamp = put(s, "lamp", v3(6, G, 0), 0);
    CHECK(sun >= 0 && cell >= 0 && lamp >= 0);
    wire(s, sun, cell, LINK_POWER); wire(s, cell, lamp, LINK_POWER);
    double made, used, all_made = 0, all_used = 0, all_stored = 0;
    s->time = at_day(0.5f);
    double stored = run_balance(s, sun, 120, &made, &used);
    CHECK(made > 0 && stored > 0, "%g %g", made, stored);
    CHECK(fabs(made - used - stored) < 0.01 * made, "noon: made %g used %g stored %g", made, used, stored);
    CHECK(dev(s, lamp)->active && dev(s, lamp)->satisfied == 1);
    s->time = at_day(0.95f);
    stored = run_balance(s, sun, 60, &made, &used);
    CHECK(made == 0 && stored < 0 && fabs(-stored - used) < 0.01 * used, "night: made %g used %g stored %g", made, used, stored);
    NEAR(used, 50, 0.5f);                                                    /* 50 W for one game hour */
    /* A whole day */
    for (int i = 0; i < 24; i++) { stored = run_balance(s, sun, 60, &made, &used); all_made += made; all_used += used; all_stored += stored; }
    CHECK(fabs(all_made - all_used - all_stored) < 0.01 * all_made, "day: made %g used %g stored %g", all_made, all_used, all_stored);
    dev(s, cell)->stored = 0.4f;
    s->time = at_day(0.95f);
    run(s, 2);
    CHECK(!dev(s, lamp)->active && dev(s, lamp)->starved && dev(s, cell)->stored == 0);
    free_sim(s);
}

static void test_sources(void) {
    sim *s = make_sim(flat);
    const int gen = put(s, "generator", v3(0, G, 0), 0), lamp = put(s, "lamp", v3(3, G, 0), 0), sw = put(s, "switch", v3(2, G, 2), 0), far = put(s, "lamp", v3(5, G, 2), 0);
    wire(s, gen, lamp, LINK_POWER); wire(s, gen, sw, LINK_POWER); wire(s, sw, far, LINK_POWER);
    s->time = at_day(0);
    run(s, 0.5f);
    CHECK(!dev(s, lamp)->active && dev(s, gen)->starved);
    bin_of(s, gen)->slot[0] = stack_make(&C, I_ROD, 1, 50);                  /* that is for reactors */
    run(s, 0.5f);
    CHECK(!dev(s, lamp)->active);
    bin_of(s, gen)->slot[1] = stack_make(&C, I_WOOD, 2, 50);
    run(s, 0.5f);
    CHECK(dev(s, lamp)->active && dev(s, far)->active);
    CHECK(slots_count(bin_of(s, gen)->slot, 4, I_WOOD) == 1);
    NEAR(dev(s, gen)->satisfied, 0.2f, 0.001f);                              /* 100 of 500 W, and burns only that much */
    const float fuel = dev(s, gen)->fuel;
    run(s, 10);
    NEAR(fuel - dev(s, gen)->fuel, 2, 0.05f);
    toggle(s, sw);
    run(s, 0.3f);
    CHECK(dev(s, lamp)->active && !dev(s, far)->active && dev(s, lamp)->power_net != dev(s, far)->power_net);
    toggle(s, sw);
    run(s, 0.3f);
    CHECK(dev(s, far)->active);
    /* Too little is shared evenly */
    const int heater = put(s, "furnace", v3(0, G, 5), 0);
    wire(s, gen, heater, LINK_POWER);
    dev(s, heater)->queue[0].recipe = 0; dev(s, heater)->queue[0].count = 1;  /* 300 W and 200 W of the recipe */
    run(s, 0.3f);
    NEAR(dev(s, lamp)->satisfied, 500 / 600.0f, 0.001f);
    NEAR(dev(s, heater)->satisfied, 500 / 600.0f, 0.001f);
    CHECK(dev(s, lamp)->starved);
    toggle(s, lamp); toggle(s, far);
    bin_of(s, gen)->slot[2] = stack_make(&C, I_WOOD, 50, 50);
    run(s, 80);
    NEAR(dev(s, heater)->temperature, 1600, 1);
    dev(s, heater)->queue[0].count = 0;
    run(s, 60);
    CHECK(dev(s, heater)->temperature < 1000 && !dev(s, heater)->active);
    network_command(s, 0, &(sim_cmd){ .kind = CMD_UNLINK, .a = id_of(s, gen) });
    toggle(s, lamp);
    run(s, 0.3f);
    int links = 0;
    for (int i = 0; i < s->link_top; i++) links += s->links[i].used;
    CHECK(!dev(s, lamp)->active && links == 1, "%d", links);
    /* Links that make no sense */
    s->event_count = 0; wire(s, lamp, lamp, LINK_POWER); CHECK(last_message(s)[0]);
    s->event_count = 0; wire(s, lamp, gen, LINK_WATER); CHECK(last_message(s)[0]);
    const int away = put(s, "battery", v3(40, G, 0), 0);
    s->event_count = 0; wire(s, lamp, away, LINK_POWER); CHECK(!strncmp(last_message(s), "Too far apart", 13));
    /* Fire needs neither plug nor queue */
    const int fire = put(s, "campfire", v3(0, G, 9), 0);
    bin_of(s, fire)->slot[0] = stack_make(&C, I_WOOD, 1, 50);
    run(s, 30);
    CHECK(dev(s, fire)->active && dev(s, fire)->temperature > 400);
    run(s, 40);
    CHECK(!dev(s, fire)->active && dev(s, fire)->temperature < 590);
    free_sim(s);
}

static float shore(float x, float z) { (void)z; return x < 0 ? -2 : 1; }
static void test_water(void) {
    sim *s = make_sim(shore);
    const float y = 1;
    const int pump = put(s, "pump", v3(4, y, 0), 0), dry = put(s, "pump", v3(30, y, 0), 0), bat = put(s, "battery", v3(6, y, 4), 0);
    const int raw = put(s, "tank", v3(8, y, 0), 0), pure = put(s, "purifier", v3(12, y, 0), 0), clean = put(s, "tank", v3(16, y, 0), 0), plot = put(s, "plot", v3(20, y, 0), 0);
    CHECK(pump >= 0 && dry >= 0 && plot >= 0);
    wire(s, bat, pump, LINK_POWER); wire(s, bat, pure, LINK_POWER); wire(s, bat, dry, LINK_POWER);
    dev(s, bat)->stored = 1000;
    wire(s, pump, raw, LINK_WATER); wire(s, raw, pure, LINK_WATER); wire(s, pure, clean, LINK_WATER); wire(s, clean, plot, LINK_WATER);
    run(s, 60);
    CHECK(!dev(s, dry)->active && dev(s, pump)->active);
    const float total = dev(s, raw)->water_stored + dev(s, pure)->water_stored + dev(s, clean)->water_stored + dev(s, plot)->water_stored;
    NEAR(total, 30, 0.3f);                                                   /* one minute at 30 l/min, all still there */
    CHECK(device_water_dirty(s, id_of(s, raw)) && !device_water_dirty(s, id_of(s, clean)) && !device_water_dirty(s, id_of(s, pure)));
    CHECK(dev(s, raw)->water_net != dev(s, clean)->water_net);
    NEAR(dev(s, plot)->water_stored, 9, 1.01f);
    network_command(s, 0, &(sim_cmd){ .kind = CMD_UNLINK, .a = id_of(s, pump) });
    const float before = dev(s, raw)->water_stored + dev(s, pure)->water_stored + dev(s, clean)->water_stored + dev(s, plot)->water_stored;
    run(s, 120);
    NEAR(dev(s, raw)->water_stored + dev(s, pure)->water_stored + dev(s, clean)->water_stored + dev(s, plot)->water_stored, before, 0.05f);
    CHECK(device_water_dirty(s, id_of(s, raw)) || dev(s, raw)->water_stored < 0.01f);
    /* Drinking */
    dev(s, clean)->water_stored = 10;
    stand(s, 17, y, 1);
    build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .a = (u32)clean });
    CHECK(s->players[0].life.water == 90 && s->players[0].life.toxicity == 0, "%g", (double)s->players[0].life.water);
    /* Rain fills collectors under the open sky */
    const int rain = put(s, "collector", v3(30, y, 6), 0);
    s->weather.rain = 1;
    run(s, 60);
    NEAR(dev(s, rain)->water_stored, 5, 0.1f);
    CHECK(device_water_dirty(s, id_of(s, rain)));
    free_sim(s);
}

static void test_farm(void) {
    sim *s = make_sim(flat);
    const int plot = put(s, "plot", v3(0, G, 0), 0);
    bin_of(s, plot)->slot[0] = stack_make(&C, I_BERRY, 1, 50);
    dev(s, plot)->water_stored = 10;
    s->weather.kind = WEATHER_CLEAR;
    for (int i = 0; i < 400 && dev(s, plot)->progress < 0.05f; i++) { run(s, 1); s->time = at_day(0.5f); dev(s, plot)->water_stored = 10; }
    CHECK(dev(s, plot)->progress > 0.01f && dev(s, plot)->filter == I_BERRY, "%g at %g C", (double)dev(s, plot)->progress, (double)dev(s, plot)->temperature);
    const float grown = dev(s, plot)->progress;
    dev(s, plot)->water_stored = 0;
    run(s, 5);
    CHECK(dev(s, plot)->progress == grown && dev(s, plot)->starved);
    dev(s, plot)->water_stored = 10;
    dev(s, plot)->progress = 0.99999f;
    run(s, 2);
    const int left = slots_count(bin_of(s, plot)->slot, 4, I_BERRY);
    CHECK(left == 4 && dev(s, plot)->progress < 0.1f, "%d", left);            /* 5 harvested, one of them set again */
    free_sim(s);
}

static void test_items(void) {
    sim *s = make_sim(flat);
    const int a = put(s, "chest", v3(0, G, 0), 0), b = put(s, "chest", v3(0, G, 10), 0), c = put(s, "chest", v3(4, G, 10), 0);
    const int c1 = put(s, "conveyor", v3(0, G, 3), 0), c2 = put(s, "conveyor", v3(0, G, 6.5f), 0), sorter = put(s, "sorter", v3(4, G, 6), 0), bat = put(s, "battery", v3(-3, G, 3), 0);
    CHECK(a >= 0 && b >= 0 && c >= 0 && c1 >= 0 && c2 >= 0 && sorter >= 0 && bat >= 0);
    wire(s, a, c1, LINK_ITEM); wire(s, c1, c2, LINK_ITEM); wire(s, c2, b, LINK_ITEM);
    wire(s, a, sorter, LINK_ITEM); wire(s, sorter, c, LINK_ITEM);
    s->event_count = 0; wire(s, a, b, LINK_ITEM); CHECK(last_message(s)[0]);
    network_command(s, 0, &(sim_cmd){ .kind = CMD_SET_FILTER, .a = id_of(s, sorter), .b = I_STEEL });
    network_command(s, 0, &(sim_cmd){ .kind = CMD_SET_FILTER, .a = id_of(s, c1), .b = I_WOOD });
    bin_of(s, a)->slot[0] = stack_make(&C, I_WOOD, 40, 50); bin_of(s, a)->slot[5] = stack_make(&C, I_STEEL, 15, 50); bin_of(s, a)->slot[6] = stack_make(&C, I_ROD, 3, 50);
    run(s, 2);
    CHECK(slots_count(bin_of(s, b)->slot, 16, I_WOOD) == 0);                  /* no power yet */
    dev(s, bat)->stored = 1000;
    wire(s, bat, c1, LINK_POWER); wire(s, c1, c2, LINK_POWER);
    run(s, 5);
    const int half = slots_count(bin_of(s, b)->slot, 16, I_WOOD);
    CHECK(half >= 17 && half <= 21, "%d", half);                               /* 4 per second */
    CHECK(count_items(s, I_WOOD) == 40 && count_items(s, I_STEEL) == 15);
    run(s, 10);
    CHECK(slots_count(bin_of(s, b)->slot, 16, I_WOOD) == 40 && slots_count(bin_of(s, c)->slot, 16, I_STEEL) == 15);
    CHECK(slots_count(bin_of(s, a)->slot, 16, I_ROD) == 3);
    /* A full chest stops the belt, a circle of belts comes to rest */
    for (int i = 0; i < 16; i++) bin_of(s, b)->slot[i] = stack_make(&C, I_WOOD, 100, 50);
    bin_of(s, a)->slot[0] = stack_make(&C, I_WOOD, 10, 50);
    wire(s, c2, c1, LINK_ITEM);
    run(s, 3);
    CHECK(slots_count(bin_of(s, a)->slot, 16, I_WOOD) == 10);
    /* The same with belts that have room of their own */
    C.pieces[P("conveyor")].slots = 4;
    const int d = put(s, "chest", v3(10, G, 0), 0), e = put(s, "conveyor", v3(10, G, 3), 0), f = put(s, "chest", v3(10, G, 6), 0);
    C.pieces[P("conveyor")].slots = 0;
    wire(s, d, e, LINK_ITEM); wire(s, e, f, LINK_ITEM); wire(s, bat, e, LINK_POWER);
    bin_of(s, d)->slot[2] = stack_make(&C, I_STEEL, 20, 50);
    run(s, 2);
    CHECK(count_items(s, I_STEEL) == 35);
    run(s, 15);
    CHECK(slots_count(bin_of(s, f)->slot, 16, I_STEEL) == 20, "%d", slots_count(bin_of(s, f)->slot, 16, I_STEEL));
    free_sim(s);
}

static void test_climate(void) {
    sim *s = make_sim(flat);
    const float y = G + 0.1f, q = PI_F * 0.5f;
    CHECK(put(s, "foundation_wood", v3(0, y, 0), 0) >= 0);
    for (int i = 0; i < 4; i++) CHECK(put(s, "wall_wood", v3(i & 1 ? (float)(i - 2) * 1.5f : 0, y, i & 1 ? 0 : (float)(i - 1) * 1.5f), i & 1 ? q : 0) >= 0, "%s", last_message(s));
    CHECK(put(s, "floor_wood", v3(0, y + 3, 0), 0) >= 0);
    const int heat = put(s, "heater", v3(0, y, 0.8f), 0), filter = put(s, "filter", v3(0, y, -0.6f), 0), bat = put(s, "battery", v3(0, G, 4), 0);
    CHECK(heat >= 0 && filter >= 0, "%s", last_message(s));
    s->weather.kind = WEATHER_BLIZZARD; s->weather.intensity = 1; s->weather.snow = 1;
    C.pieces[P("battery")].power_store = 1e5f;
    dev(s, bat)->stored = 1e5f;
    s->time = at_day(0);
    run(s, 0.5f);
    const room *r = room_at(s, v3(0, y, 0));
    CHECK(r && r->airtight && r->cells == 1);
    if (!r) return;
    const float cold = r->temperature;
    wire(s, bat, heat, LINK_POWER); wire(s, bat, filter, LINK_POWER);
    run(s, 300);
    CHECK(r->temperature > 18 && r->temperature < 24 && cold < 18, "%g -> %g", (double)cold, (double)r->temperature);
    CHECK(r->clean > 0.9f, "%g", (double)r->clean);
    /* Changing something elsewhere keeps the air */
    CHECK(put(s, "foundation_wood", v3(3, y, 0), 0) >= 0);
    tick(s);
    CHECK(room_at(s, v3(0, y, 0)) && room_at(s, v3(0, y, 0))->clean > 0.9f);
    toggle(s, heat); toggle(s, filter);
    run(s, 900);
    r = room_at(s, v3(0, y, 0));
    const float outside = air_temperature(&s->weather, BIOME_FOREST, s->time, y);
    CHECK(fabsf(r->temperature - outside) < 3 && r->clean < 0.1f, "%g, outside %g, clean %g", (double)r->temperature, (double)outside, (double)r->clean);
    free_sim(s);
}

static void test_speed(void) {
    sim *s = make_sim(flat);
    static const char *const kinds[8] = { "solar", "battery", "lamp", "tank", "plot", "chest", "sorter", "switch" };
    int last = -1, n = 0;
    for (int i = 0; i < 1500; i++) {
        const int k = put(s, kinds[i % 8], v3(-100 + 5 * (float)(i % 40), G, -100 + 5 * (float)(i / 40)), 0);
        if (k < 0) continue;
        n++;
        if (last >= 0 && i % 40) { wire(s, last, k, LINK_POWER); wire(s, last, k, LINK_ITEM); wire(s, last, k, LINK_WATER); }
        last = k;
    }
    tick(s);
    double t = now_ms(), worst = 0;
    for (int i = 0; i < 600; i++) { const double a = now_ms(); network_tick(s); s->tick++; worst = fmax(worst, now_ms() - a); }
    printf("%d devices, %d links: %.3f ms per tick, worst %.3f ms\n", n, s->link_top, (now_ms() - t) / 600, worst);
    free_sim(s);
}

int main(void) {
    make_content();
    test_day_night();
    test_sources();
    test_water();
    test_farm();
    test_items();
    test_climate();
    test_speed();
    printf("network: %d failures\n", failures);
    return failures != 0;
}
