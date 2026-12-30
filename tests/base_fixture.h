/* A small hand-made game for the base building tests: flat or custom ground, own content, no nature. */
#pragma once
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#pragma GCC diagnostic ignored "-Wformat-zero-length"
#pragma GCC diagnostic ignored "-Wunused-function"

/* Never called here. Only lets the tests link while common/world has no world_populate yet. */
__attribute__((weak)) void world_populate(world_layout *o, const terrain *t, const struct content *c) { (void)o; (void)t; (void)c; }

static int failures;
#define CHECK(x, ...) do { if (!(x)) { failures++; printf("%s:%d: %s ", __FILE__, __LINE__, #x); printf("" __VA_ARGS__); printf("\n"); } } while (0)
#define NEAR(a, b, e) CHECK(fabsf((float)(a) - (float)(b)) <= (e), "(%g, expected %g)", (double)(a), (double)(b))

static content C;
enum { I_WOOD, I_STEEL, I_ROD, I_BERRY, I_COUNT };

static int add_model(const char *id, const box *b, int n) {
    model_def *m = &C.models[C.model_count];
    snprintf(m->id, sizeof m->id, "%s", id);
    m->box_first = (u16)C.box_count; m->box_count = (u16)n;
    for (int i = 0; i < n; i++) C.boxes[C.box_count++] = b[i];
    return C.model_count++;
}
static piece_def *add_piece(const char *id, int shape, int tier, int model) {
    piece_def *p = &C.pieces[C.piece_count++];
    snprintf(p->id, sizeof p->id, "%s", id); snprintf(p->name, sizeof p->name, "%s", id);
    p->shape = (u8)shape; p->tier = (u8)tier; p->model = (u16)model; p->research = p->upgrade_to = NONE16;
    p->hp = 200; p->cost[0] = (amount){ I_WOOD, 4 }; p->cost_count = 1;
    return p;
}
static piece_def *add_prop(const char *id, int kind, vec3 half) {
    const box b = { { 0, half.y, 0 }, half };
    piece_def *p = add_piece(id, SHAPE_PROP, 0, add_model(id, &b, 1));
    p->device = (u8)kind;
    return p;
}
static int P(const char *id) { for (int i = 0; i < C.piece_count; i++) if (!strcmp(C.pieces[i].id, id)) return i; printf("no piece %s\n", id); exit(1); }

static void make_content(void) {
    memset(&C, 0, sizeof C);
    static const char *const items[I_COUNT] = { "wood", "steel", "fuel_rod", "berries" };
    for (int i = 0; i < I_COUNT; i++) {
        item_def *d = &C.items[C.item_count++];
        snprintf(d->id, sizeof d->id, "%s", items[i]); snprintf(d->name, sizeof d->name, "%s", items[i]);
        d->stack_max = 100; d->material = 0xff; d->ammo = d->teaches = NONE16; d->wear = d->part = 0xff;
    }
    C.items[I_WOOD].fuel = 60; C.items[I_ROD].fuel = 14400; C.items[I_BERRY].food = 5; C.items[I_BERRY].kind = ITEM_CONSUMABLE;
    C.node_count = 1; C.nodes[0].pickup = 1; C.nodes[0].yield[0] = (amount){ I_BERRY, 2 };
    C.recipe_count = 1; C.recipes[0].station = STATION_ARC_FURNACE; C.recipes[0].power = 200; C.recipes[0].seconds = 1e6f; C.recipes[0].research = NONE16;
    C.research_count = 1;

    static const char *const tiers[4] = { "wood", "scrap", "concrete", "composite" };
    static const float load[4] = { 1.4f, 1.68f, 2.24f, 1.54f }, strength[4] = { 8, 11, 18, 30 };
    static const struct { const char *name; int shape, airtight, n; box b[10]; } shapes[] = {
        { "foundation", SHAPE_FOUNDATION, 1, 1, { { { 0, -0.75f, 0 }, { 1.5f, 0.75f, 1.5f } } } },
        { "floor", SHAPE_FLOOR, 1, 1, { { { 0, -0.1f, 0 }, { 1.5f, 0.1f, 1.5f } } } },
        { "wall", SHAPE_WALL, 1, 1, { { { 0, 1.45f, 0 }, { 1.5f, 1.45f, 0.1f } } } },
        { "doorway", SHAPE_DOORWAY, 0, 3, { { { -1.05f, 1.45f, 0 }, { 0.45f, 1.45f, 0.1f } }, { { 1.05f, 1.45f, 0 }, { 0.45f, 1.45f, 0.1f } }, { { 0, 2.6f, 0 }, { 0.6f, 0.3f, 0.1f } } } },
        { "window", SHAPE_WINDOW, 1, 2, { { { 0, 0.5f, 0 }, { 1.5f, 0.5f, 0.1f } }, { { 0, 2.55f, 0 }, { 1.5f, 0.35f, 0.1f } } } },
        { "door", SHAPE_DOOR, 1, 1, { { { 0.6f, 1.14f, 0 }, { 0.59f, 1.14f, 0.05f } } } },
        { "pillar", SHAPE_PILLAR, 0, 1, { { { 0, 1.45f, 0 }, { 0.15f, 1.45f, 0.15f } } } },
        { "half_wall", SHAPE_HALF_WALL, 0, 1, { { { 0, 0.55f, 0 }, { 1.5f, 0.55f, 0.1f } } } },
        { "fence", SHAPE_FENCE, 0, 1, { { { 0, 0.8f, 0 }, { 1.5f, 0.8f, 0.06f } } } },
    };
    box slope[10];
    for (int i = 0; i < 10; i++) slope[i] = (box){ { 0, 0.15f + 0.3f * (float)i, 1.35f - 0.3f * (float)i }, { 1.5f, 0.15f, 0.16f } };
    for (int t = 0; t < 4; t++) {
        char id[40];
        for (size_t k = 0; k < COUNT(shapes) + 2; k++) {
            const int extra = (int)k - (int)COUNT(shapes);
            snprintf(id, sizeof id, "%s_%s", extra < 0 ? shapes[k].name : extra ? "stairs" : "roof", tiers[t]);
            piece_def *p = add_piece(id, extra < 0 ? shapes[k].shape : extra ? SHAPE_STAIRS : SHAPE_ROOF, t, extra < 0 ? add_model(id, shapes[k].b, shapes[k].n) : add_model(id, slope, 10));
            p->airtight = (u8)(extra < 0 ? shapes[k].airtight : !extra);
            p->needs_support = p->shape != SHAPE_FOUNDATION && p->shape != SHAPE_FENCE;
            p->load = load[t]; p->strength = strength[t];
            if (t < 3) p->upgrade_to = (u16)(C.piece_count - 1 + (int)COUNT(shapes) + 2);
        }
    }
    add_prop("solar", DEVICE_SOLAR, v3(0.95f, 0.7f, 0.6f))->power = 200;
    add_prop("wind", DEVICE_WIND, v3(0.3f, 3, 0.3f))->power = 150;
    piece_def *p = add_prop("generator", DEVICE_GENERATOR, v3(0.7f, 0.55f, 0.45f)); p->power = 500; p->slots = 4;
    p = add_prop("reactor", DEVICE_REACTOR, v3(1.2f, 1.4f, 1.2f)); p->power = 5000; p->slots = 2;
    add_prop("battery", DEVICE_BATTERY, v3(0.4f, 0.4f, 0.3f))->power_store = 1000;
    p = add_prop("lamp", DEVICE_LIGHT, v3(0.15f, 0.1f, 0.1f)); p->power = -50; p->light_radius = 8;
    add_prop("switch", DEVICE_SWITCH, v3(0.15f, 0.2f, 0.08f));
    p = add_prop("heater", DEVICE_HEATER, v3(0.4f, 0.45f, 0.2f)); p->power = -100; p->heat = 3000;
    p = add_prop("pump", DEVICE_PUMP, v3(0.4f, 0.5f, 0.4f)); p->power = -40; p->water = 30;
    p = add_prop("collector", DEVICE_RAIN_COLLECTOR, v3(0.7f, 0.6f, 0.7f)); p->water = 5; p->water_store = 50;
    add_prop("tank", DEVICE_TANK, v3(0.8f, 1.1f, 0.8f))->water_store = 200;
    p = add_prop("purifier", DEVICE_PURIFIER, v3(0.5f, 0.8f, 0.4f)); p->power = -60; p->water = 10; p->water_store = 10;
    p = add_prop("plot", DEVICE_FARM_PLOT, v3(1, 0.2f, 1)); p->water = -1; p->water_store = 10; p->slots = 4;
    add_prop("chest", DEVICE_CONTAINER, v3(0.5f, 0.35f, 0.3f))->slots = 16;
    p = add_prop("conveyor", DEVICE_CONVEYOR, v3(0.4f, 0.35f, 1.5f)); p->power = -20; p->item_rate = 4;
    add_prop("sorter", DEVICE_SORTER, v3(0.5f, 0.5f, 0.5f))->item_rate = 4;
    p = add_prop("furnace", DEVICE_STATION, v3(1, 1.2f, 1)); p->power = -300; p->max_temperature = 1600; p->station = STATION_ARC_FURNACE; p->slots = 4;
    p = add_prop("campfire", DEVICE_STATION, v3(0.45f, 0.15f, 0.45f)); p->max_temperature = 600; p->heat = 1000; p->slots = 4; p->station = STATION_CAMPFIRE;
    add_prop("filter", DEVICE_AIR_FILTER, v3(0.5f, 0.8f, 0.4f))->power = -30;
    add_prop("table", DEVICE_NONE, v3(0.8f, 0.4f, 0.5f));
}

/* Game time does not start at midnight. */
static double at_day(float fraction) { return ((double)fraction + 1 - (double)day_fraction(0)) * DAY_SECONDS; }
static float flat(float x, float z) { (void)x; (void)z; return 10; }
static sim *make_sim(float (*height)(float, float)) {
    sim *s = calloc(1, sizeof *s);
    s->ground = calloc(1, sizeof *s->ground);
    s->layout = calloc(1, sizeof *s->layout);
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        s->ground->height[z * TERRAIN_N + x] = height((float)x * TERRAIN_STEP - WORLD_HALF, (float)z * TERRAIN_STEP - WORLD_HALF);
        s->ground->biome[z * TERRAIN_N + x] = BIOME_FOREST;
    }
    s->c = &C;
    s->phys = phys_create(s->ground);
    s->rng = rng_seed(1);
    s->time = at_day(0.5f);
    /* A game of one's own, as sim_create leaves it: player 0 is there, and all that gets built is base 0 */
    s->players[0].used = s->players[0].online = 1;
    s->player_top = 1;
    s->bases[0] = (base_state){ .used = 1, .who = NOBODY };
    s->players[0].open_container = s->players[0].open_device = s->players[0].bed_piece = NONE32;
    for (int i = 0; i < MAX_PIECES; i++) { s->pieces[i].def = s->pieces[i].device = s->pieces[i].owner = s->pieces[i].base = NONE16; s->pieces[i].body = PHYS_NONE; }
    for (int i = 0; i < MAX_DROPS; i++) s->drops[i].stack = EMPTY_STACK;
    for (int i = 0; i < BAG_SLOTS; i++) s->players[0].bag[i] = EMPTY_STACK;
    for (int i = 0; i < WEAR_COUNT; i++) s->players[0].worn[i] = EMPTY_STACK;
    s->players[0].life.health = 100; s->players[0].life.water = 50;
    s->players[0].carry_max = 1000;
    s->players[0].cheats.build_free = 1;
    return s;
}
static void free_sim(sim *s) { phys_destroy(s->phys); build_forget(s); rooms_forget(s); near_forget(s); stock_forget(s); stamps_forget(s); free(s->base_cells); free(s->ground); free(s->layout); free(s); }

static void stand(sim *s, float x, float y, float z) { s->players[0].body.pos = v3(x, y, z); }
static const char *last_message(const sim *s) { for (int i = s->event_count; i--;) if (s->events[i].kind == EV_MESSAGE) return s->events[i].text; return ""; }
static int count_events(const sim *s, int kind) { int n = 0; for (int i = 0; i < s->event_count; i++) n += s->events[i].kind == kind; return n; }

static void tick(sim *s) {
    s->event_count = 0;
    network_tick(s); build_tick(s); rooms_tick(s);
    s->time += (double)SIM_DT; s->tick++;
}
static void run(sim *s, float seconds) { for (int i = 0; i < (int)(seconds * SIM_HZ + 0.5f); i++) tick(s); }

/* Places by command from next to the spot, as the host: how much one player may build is not what these halls are
 * about (test_rules.c). Returns the piece index or -1. */
static int put(sim *s, const char *id, vec3 pos, float yaw) {
    const vec3 before = s->players[0].body.pos;
    const u8 ghost = s->players[0].cheats.noclip;
    s->players[0].cheats.noclip = 1;
    stand(s, pos.x + 1, pos.y, pos.z + 1);
    s->event_count = 0;
    build_command(s, 0, &(sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)P(id), .pos = pos, .yaw = yaw });
    s->players[0].body.pos = before;
    s->players[0].cheats.noclip = ghost;
    for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_PIECE_PLACED) return (int)s->events[i].index;
    return -1;
}
static device *dev(sim *s, int piece_index) { return &s->devices[s->pieces[piece_index].device]; }
static u32 id_of(const sim *s, int piece_index) { return s->pieces[piece_index].device; }
static void wire(sim *s, int a, int b, int kind) { network_command(s, 0, &(sim_cmd){ .kind = CMD_LINK, .a = id_of(s, a), .b = id_of(s, b), .n = (u32)kind }); }
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);   /* cpu time: a busy machine does not fail the speed limits */ return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
