#include "sim_fixture.h"
#include <time.h>

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
static void step(sim *s, const sim_input *in, int ticks) { for (int i = 0; i < ticks; i++) sim_tick(s, in, 1, 0, 0); }
static void order(sim *s, const sim_input *in, sim_cmd c) { sim_tick(s, in, 1, &c, 1); }
static int saw(const sim *s, event_kind k) { for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == k) return 1; return 0; }

static void test_movement(void) {
    sim *s = fixture_sim(1);
    s->layout->node_count = 0; /* open field */
    sim_rebuild(s);
    s->cheats.no_weather = 1;
    sim_input in = { 0 };
    step(s, &in, 30);
    CHECK(s->players[0].body.grounded);
    const float start = s->players[0].body.pos.y;
    in.jump = 1;
    step(s, &in, 1);
    in.jump = 0;
    float top = 0;
    for (int i = 0; i < 60; i++) { step(s, &in, 1); top = maxf(top, s->players[0].body.pos.y - start); }
    CHECK(top > 0.95f && top < 1.25f && s->players[0].body.grounded);
    static const struct { u8 sprint, crouch; float speed; } gaits[] = { { 0, 0, 4 }, { 1, 0, 6.5f }, { 0, 1, 2 } };
    for (size_t g = 0; g < COUNT(gaits); g++) {
        in = (sim_input){ .move_z = -1, .sprint = gaits[g].sprint, .crouch = gaits[g].crouch };
        s->players[0].life.stamina = 100;
        step(s, &in, 60);
        const vec3 from = s->players[0].body.pos;
        step(s, &in, 60);
        CHECK(fabsf(from.z - s->players[0].body.pos.z - gaits[g].speed) < 0.2f); /* forward is -z at yaw 0 */
    }
    s->players[0].life.health = 100;
    s->players[0].body.pos.y += 9;
    s->players[0].body.grounded = 0;
    in = (sim_input){ 0 };
    step(s, &in, 120);
    CHECK(s->players[0].life.health < 80 && s->players[0].life.health > 10);
    /* Too much to carry */
    clear_bag(s);
    for (int i = 0; i < 2; i++) s->players[0].bag[i] = stack_make(&g_c, I_IRON, 50, 50);
    s->players[0].life.fracture = 0;
    in.move_z = -1; in.sprint = 1;
    step(s, &in, 60);
    CHECK(s->players[0].carry_weight > s->players[0].carry_max && !s->players[0].sprinting && v3_len(s->players[0].body.vel) < 2);
    in = (sim_input){ .move_z = -1, .pitch = 1 };
    s->players[0].cheats.noclip = 1;
    const float low = s->players[0].body.pos.y;
    step(s, &in, 60);
    CHECK(s->players[0].body.pos.y > low + 5);
    sim_destroy(s);
}

static void test_harvest(void) {
    sim *s = fixture_sim(2);
    s->layout->node_count = 2;
    const vec3 at = s->players[0].body.pos;
    for (int i = 0; i < 2; i++) {
        s->layout->nodes[i] = (node_spawn){ (u16)i, v3(at.x + (i ? 1.5f : -1.5f), 20, at.z), 0, 1 };
        s->nodes[i] = (node_state){ .hp = 10 };
    }
    sim_rebuild(s);
    clear_bag(s);
    sim_input in = { .yaw = -PI_F / 2, .pitch = -0.7f }; /* towards +x */
    step(s, &in, 5);
    CHECK(s->players[0].target.kind == BODY_NODE && s->players[0].target.index == 1);
    order(s, &in, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(have(s, I_APPLE) == 3 && s->nodes[1].gone);
    item_stats tool = { 0 };
    node_hit(s, 0, 0, &tool, at);
    CHECK(s->nodes[0].hp == 10);
    tool.v[STAT_chop] = 2.5f;
    for (int i = 0; i < 4; i++) node_hit(s, 0, 0, &tool, at);
    CHECK(s->nodes[0].gone && have(s, I_LOG) >= 14 && have(s, I_LOG) <= 20);
    /* Grows back once nobody is near */
    s->players[0].body.pos = v3_add(at, v3(60, 0, 0));
    in = (sim_input){ 0 };
    s->nodes[0].respawn = 1;
    step(s, &in, 180);
    CHECK(!s->nodes[0].gone && s->nodes[0].hp > 0 && s->nodes[1].gone);

    /* Dropping and picking up */
    clear_bag(s);
    s->players[0].bag[0] = stack_make(&g_c, I_AXE, 1, 77);
    order(s, &in, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    CHECK(have(s, I_AXE) == 0);
    in.pitch = -0.8f;
    step(s, &in, 60);
    int lying = -1;
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used) lying = i;
    CHECK(lying >= 0 && v3_len(s->drops[lying].vel) == 0 && fabsf(s->drops[lying].pos.y - 20) < 0.2f);
    if (lying >= 0) {
        const vec3 to = v3_norm(v3_sub(v3_add(s->drops[lying].pos, v3(0, 0.1f, 0)), player_eye(s, 0)));
        in.yaw = atan2f(-to.x, -to.z); in.pitch = asinf(to.y);
        step(s, &in, 1);
        CHECK(s->players[0].target.kind == BODY_DROP);
        order(s, &in, (sim_cmd){ .kind = CMD_INTERACT });
        CHECK(have(s, I_AXE) == 1);
    }
    sim_destroy(s);
}

static void test_loot(void) {
    sim *a = fixture_sim(9), *b = fixture_sim(9);
    sim *const both[2] = { a, b };
    const sim_input in = { 0 };
    if (!a->layout->loot_count) { /* the world generator found no place for it */
        for (int k = 0; k < 2; k++) {
            both[k]->layout->loot_count = 1;
            both[k]->layout->loot[0] = (loot_spawn){ .table = 0, .pos = both[k]->players[0].body.pos };
            both[k]->container_top = maxi(both[k]->container_top, 1);
            both[k]->containers[0] = (container){ .used = 1, .slots = 16, .kind = 1 };
            for (int i = 0; i < CONTAINER_SLOTS; i++) both[k]->containers[0].slot[i] = EMPTY_STACK;
        }
    }
    step(b, &in, 500); /* opened later, same content */
    for (int k = 0; k < 2; k++) {
        both[k]->players[0].target = (sim_target){ .kind = BODY_LOOT, .index = 0 };
        player_command(both[k], 0, &(sim_cmd){ .kind = CMD_INTERACT });
        CHECK(both[k]->players[0].open_container == 0 && both[k]->containers[0].looted);
    }
    int stacks = 0;
    for (int i = 0; i < 16; i++) {
        const item_stack *x = &a->containers[0].slot[i], *y = &b->containers[0].slot[i];
        CHECK(stack_empty(x) == stack_empty(y) && (stack_empty(x) || (x->item == y->item && x->count == y->count && x->quality == y->quality)));
        stacks += !stack_empty(x);
    }
    CHECK(stacks > 0);
    sim_destroy(a);
    sim_destroy(b);
}

static void test_core(void) {
    sim *s = fixture_sim(5);
    CHECK(s->pieces[0].used && s->pieces[0].def == P_CORE);
    s->players[0].body.pos = v3_add(s->pieces[0].pos, v3(1.5f, 0, 0));
    const sim_input in = { 0 };
    clear_bag(s);
    order(s, &in, (sim_cmd){ .kind = CMD_USE_PIECE, .a = 0 });
    CHECK(s->climate_stage == 0);
    for (int i = 0; i < 5; i++) {
        s->players[0].bag[0] = stack_make(&g_c, I_PART1 + i, 1, 50);
        s->players[0].body.pos = v3_add(s->pieces[0].pos, v3(1.5f, 0, 0));
        order(s, &in, (sim_cmd){ .kind = CMD_USE_PIECE, .a = 0 });
        CHECK(s->climate_stage == i + 1 && saw(s, EV_OBJECTIVE) && saw(s, EV_GAME_WON) == (i == 4));
    }
    step(s, &in, 300);
    CHECK(s->pieces[0].used); /* it stands on its own */
    sim_destroy(s);
}

/* The same script of keys and commands, meaningful or not */
static void play(sim *s, u64 seed, int ticks, u64 *mid) {
    rng r = rng_seed(seed);
    sim_input in = { 0 };
    for (int i = 0; i < ticks; i++) {
        if (i % 20 == 0) {
            in = (sim_input){ .move_x = rng_range(&r, -1, 1), .move_z = rng_range(&r, -1, 0.3f), .yaw = in.yaw + rng_range(&r, -0.5f, 0.5f), .pitch = rng_range(&r, -0.9f, 0.4f),
                              .jump = rng_below(&r, 6) == 0, .sprint = rng_below(&r, 3) == 0, .crouch = rng_below(&r, 5) == 0, .attack = rng_below(&r, 2) == 0, .aim = rng_below(&r, 4) == 0 };
        }
        sim_cmd c[2];
        const int n = i % 7 ? 0 : 1 + (int)rng_below(&r, 2);
        for (int k = 0; k < n; k++) {
            c[k] = (sim_cmd){ .kind = (u16)rng_below(&r, CMD_SLEEP + 1), .a = rng_below(&r, 48), .b = rng_below(&r, 3) ? NONE32 : rng_below(&r, 48), .n = rng_below(&r, 4),
                              .pos = s->players[0].body.pos, .yaw = rng_range(&r, -3, 3), .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } };
            if (rng_below(&r, 4) == 0) c[k].kind = CMD_INTERACT;
        }
        sim_tick(s, &in, 1, c, n);
        if (i == ticks / 2) *mid = sim_hash(s);
    }
}

static void stock(sim *s) {
    for (int i = 0; i < 25; i++) player_give(s, 0, stack_make(s->c, i * 7 % s->c->item_count, 5, 50));
}

static void test_determinism(const content *c, const char *name, int own_world) {
    u64 mid[3] = { 0 }, end[3];
    for (int k = 0; k < 3; k++) {
        const u64 seed = k == 2 ? 78 : 77;
        sim *s;
        if (own_world) s = sim_create(c, seed, MAP_REGION, 0); else s = fixture_sim(seed);
        s->cheats.no_ai = 0;
        stock(s);
        play(s, seed, 5000, &mid[k]);
        end[k] = sim_hash(s);
        sim_destroy(s);
    }
    printf("%s: %016llx %016llx %016llx\n", name, (unsigned long long)end[0], (unsigned long long)end[1], (unsigned long long)end[2]);
    CHECK(mid[0] == mid[1] && end[0] == end[1] && end[0] != end[2]);
}

static void test_cost(sim *s) {
    const sim_input in = { .move_z = -1 };
    step(s, &in, 60);
    double ours = 0;
    const int ticks = 1000;
    for (int i = 0; i < ticks; i++) {
        s->event_count = 0;
        const double a = now_ms();
        player_tick(s, 0, &in);
        survival_tick(s);
        craft_tick(s);
        nodes_tick(s);
        items_tick(s);
        ours += now_ms() - a;
        s->tick++;
    }
    printf("player, survival, craft, nodes and items: %.4f ms per tick (sanitizers included)\n", ours / ticks);
    CHECK(ours / ticks < 2);
}

int main(void) {
    fixture_content();
    test_movement();
    test_harvest();
    test_loot();
    test_core();
    test_determinism(&g_c, "fixture", 0);

    static content real;
    if (content_load(&real, "common/data") == 0 && real.item_count && real.node_count) {
        test_determinism(&real, "game data", 1);
        sim *s = sim_create(&real, 5, MAP_REGION, 0);
        printf("start gear: %s; %d nodes, %d props, %d loot, %d pieces\n", stack_empty(&s->players[0].bag[0]) ? "none" : real.items[s->players[0].bag[0].item].id,
               s->layout->node_count, s->layout->prop_count, s->layout->loot_count, s->piece_top);
        test_cost(s);
        sim_destroy(s);
    } else {
        printf("no game data yet: %s\n", real.error);
        sim *s = fixture_sim(5);
        test_cost(s);
        sim_destroy(s);
    }
    printf("sim: %s\n", g_failed ? "FAILED" : "ok");
    return g_failed != 0;
}
