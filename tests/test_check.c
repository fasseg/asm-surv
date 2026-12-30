/* What comes in from outside: dice that cannot be foretold, inputs made whole, orders measured against what the
 * server knows, and a list of what was turned away for whoever judges players. */
#include "players_fixture.h"

#define SAVE "build/tests/check.sav"

/* --- dice --- */

static void look_at(const sim *s, driver *d, u32 who, vec3 at) {
    const vec3 to = v3_sub(at, player_eye(s, who));
    d->in[who].yaw = atan2f(-to.x, -to.z);
    d->in[who].pitch = atan2f(to.y, hypotf(to.x, to.z));
}
/* Opens the first crates of the world and says what was in them */
static u64 crates(sim *s, int count) {
    static driver d;
    d = (driver){ 0 };
    u64 h = 14695981039346656037ull;
    int opened = 0;
    for (int i = 0; i < s->layout->loot_count && opened < count; i++) {
        const vec3 at = s->layout->loot[i].pos;
        put_player(s, 0, at.x + 1.6f, at.z);
        s->players[0].body.pos.y = maxf(s->players[0].body.pos.y, at.y);
        tick(s, &d);
        look_at(s, &d, 0, v3_add(at, v3(0, 0.35f, 0)));
        tick(s, &d); tick(s, &d);
        order(&d, 0, (sim_cmd){ .kind = CMD_INTERACT });
        tick(s, &d);
        if (s->players[0].open_container != (u32)i) continue;
        opened++;
        h = hash_bytes(s->containers[i].slot, sizeof s->containers[i].slot, h);
        order(&d, 0, (sim_cmd){ .kind = CMD_CLOSE });
    }
    CHECK(opened == count, "%d crates opened", opened);
    return h;
}
static int holds(const void *data, size_t size, u64 secret) {
    for (size_t i = 0; i + sizeof secret <= size; i++) if (!memcmp((const u8 *)data + i, &secret, sizeof secret)) return 1;
    return 0;
}

static void test_dice(void) {
    const u64 secret = 0x5eed0fa5e12e7a11ull;
    sim *a = world_flat(11), *b = world_flat(11), *c = world_flat(11);
    CHECK(a->secret == a->seed, "a game of one's own rolls from its seed, as it always did");
    sim_set_secret(b, secret); sim_set_secret(c, secret);
    CHECK(b->secret == secret && b->seed == a->seed);
    /* The map is the seed's alone */
    CHECK(!memcmp(a->layout, b->layout, sizeof *a->layout) && !memcmp(a->nodes, b->nodes, sizeof a->nodes), "the secret changed the map");
    /* What is in the crates is the secret's */
    for (sim *s = a; s; s = s == a ? b : s == b ? c : 0) s->cheats.no_ai = 1;
    const u64 in_a = crates(a, 6), in_b = crates(b, 6), in_c = crates(c, 6);
    CHECK(in_a != in_b, "who knows the seed knows the crates");
    CHECK(in_b == in_c, "the same secret, other crates");
    /* And the weather, the bites, the yields */
    static driver d;
    d = (driver){ 0 };
    int leaked = 0;
    for (int t = 0; t < 3000; t++) {
        tick(a, &d); tick(b, &d); tick(c, &d);
        leaked += holds(b->events, sizeof b->events[0] * (size_t)b->event_count, secret) || holds(b->refusals, sizeof b->refusals[0] * (size_t)b->refusal_count, secret);
    }
    CHECK(memcmp(&a->weather, &b->weather, sizeof a->weather) != 0 && a->rng.state != b->rng.state, "who knows the seed knows the weather");
    CHECK(!memcmp(&b->weather, &c->weather, sizeof b->weather) && sim_hash(b) == sim_hash(c) && sim_hash(a) != sim_hash(b));
    CHECK(!leaked, "the secret was in an event");
    /* Fresh randomness on top: the two part ways */
    sim_stir(b, 0x1234);
    CHECK(b->rng.state != c->rng.state && b->secret == c->secret);
    /* The save keeps it, which is why a save is not for clients */
    char error[100] = "";
    CHECK(sim_save(b, SAVE) == 0);
    sim *e = world_flat(11);
    CHECK(sim_load(e, SAVE, error, sizeof error) == 0 && e->secret == secret && e->rng.state == b->rng.state, "%s", error);
    sim_destroy(a); sim_destroy(b); sim_destroy(c); sim_destroy(e);
    printf("  crates and weather follow the secret, the map follows the seed\n");
}

/* --- inputs --- */

static float bits(u32 b) { float f; memcpy(&f, &b, sizeof f); return f; }

static void test_inputs(void) {
    const float nan = bits(0x7fc00000u), inf = bits(0x7f800000u);
    /* in, what comes out, and whether it counts as a fault */
    const struct { sim_input in, out; int bad; } cases[] = {
        { { 0.5f, -0.5f, 1, 0.2f, 1, 0, 1, 0, 1 }, { 0.5f, -0.5f, 1, 0.2f, 1, 0, 1, 0, 1 }, 0 },
        { { 1, 1 }, { 0.70710677f, 0.70710677f }, 0 },                         /* two keys at once: shortened, no fault */
        { { -1, 1 }, { -0.70710677f, 0.70710677f }, 0 },
        { { nan, 1 }, { 0, 1 }, 1 },
        { { 1, -inf }, { 1, 0 }, 1 },
        { { 1e30f, 0 }, { 1, 0 }, 1 },
        { { 3, 4 }, { 0.70710677f, 0.70710677f }, 1 },
        { { 0, 0, nan, nan }, { 0 }, 1 },
        { { 0, 0, 100, 0 }, { 0, 0, remainderf(100, 2 * PI_F), 0 }, 1 },
        { { 0, 0, -3.1f, 1.55f }, { 0, 0, -3.1f, 1.55f }, 0 },
        { { 0, 0, 0, 2.5f }, { 0, 0, 0, 1.55f }, 1 },
        { { 0, 0, 0, -inf }, { 0 }, 1 },
        { { .jump = 2 }, { .jump = 1 }, 1 },
        { { .aim = 255, .attack = 1 }, { .aim = 1, .attack = 1 }, 1 },
    };
    for (size_t i = 0; i < COUNT(cases); i++) {
        sim_input in = cases[i].in;
        const int bad = sim_input_clean(&in);
        const sim_input *o = &cases[i].out;
        CHECK(bad == cases[i].bad && fabsf(in.move_x - o->move_x) < 1e-6f && fabsf(in.move_z - o->move_z) < 1e-6f && fabsf(in.yaw - o->yaw) < 1e-6f && fabsf(in.pitch - o->pitch) < 1e-6f &&
              in.jump == o->jump && in.sprint == o->sprint && in.crouch == o->crouch && in.attack == o->attack && in.aim == o->aim,
              "case %zu: %d, %g %g %g %g, %d %d %d %d %d", i, bad, (double)in.move_x, (double)in.move_z, (double)in.yaw, (double)in.pitch, in.jump, in.sprint, in.crouch, in.attack, in.aim);
        sim_input again = in;
        CHECK(!sim_input_clean(&again) || cases[i].bad, "a clean input was mended again");
        CHECK(isfinite(in.move_x) && isfinite(in.move_z) && in.move_x * in.move_x + in.move_z * in.move_z <= 1.0001f);
    }
    /* Every pattern of bits ends up whole */
    rng r = rng_seed(3);
    for (int i = 0; i < 200000; i++) {
        sim_input in = { bits(rng_u32(&r)), bits(rng_u32(&r)), bits(rng_u32(&r)), bits(rng_u32(&r)), (u8)rng_u32(&r), (u8)rng_u32(&r), (u8)rng_u32(&r), (u8)rng_u32(&r), (u8)rng_u32(&r) };
        sim_input_clean(&in);
        const int whole = isfinite(in.move_x) && isfinite(in.move_z) && in.move_x * in.move_x + in.move_z * in.move_z <= 1.0001f && fabsf(in.yaw) <= 7 && fabsf(in.pitch) <= 1.5708f &&
                          in.jump <= 1 && in.sprint <= 1 && in.crouch <= 1 && in.attack <= 1 && in.aim <= 1;
        if (!whole) { CHECK(whole, "%g %g %g %g", (double)in.move_x, (double)in.move_z, (double)in.yaw, (double)in.pitch); break; }
    }

    /* In the world: four walk north for three seconds. One presses two keys, one sends nonsense, one sends what cannot be */
    sim *s = world_flat(12);
    crowd(s, 5);
    s->cheats.no_ai = s->cheats.no_weather = 1;
    static driver d;
    d = (driver){ 0 };
    const vec3 lane = clearing(s, 700, 700, 13);
    for (int w = 0; w < 5; w++) put_player(s, (u32)w, lane.x - 5 + 2.5f * (float)w, lane.z + 5);
    for (int t = 0; t < 30; t++) tick(s, &d);
    vec3 from[5];
    for (int w = 0; w < 5; w++) from[w] = s->players[w].body.pos;
    const float yaw3 = s->players[3].yaw;
    int faults[5] = { 0 }, classes = 0;
    enum { WALK = 90 };
    for (int t = 0; t < WALK; t++) {
        d.in[0] = (sim_input){ 0, -1 };
        d.in[1] = (sim_input){ 1, -1 };
        d.in[2] = (sim_input){ 1e30f, -inf, 0, 0, 0, 0, 0, 0, 0 };
        d.in[3] = (sim_input){ nan, nan, nan, nan, 7, 0, 0, 0, 0 };
        d.in[4] = (sim_input){ 0, -1, 0, 0, 0, 3, 0, 0, 0 };                   /* "sprint harder" */
        tick(s, &d);
        for (int i = 0; i < s->refusal_count; i++) {
            const sim_refusal *x = &s->refusals[i];
            if (x->who < 5) faults[x->who]++;
            classes += x->cmd != CMD_NONE || x->reason != REFUSE_VALUE || x->late;
        }
    }
    float gone[5];
    for (int w = 0; w < 5; w++) gone[w] = hypotf(s->players[w].body.pos.x - from[w].x, s->players[w].body.pos.z - from[w].z);
    CHECK(faults[0] == 0 && faults[1] == 0 && faults[2] == WALK && faults[3] == WALK && faults[4] == WALK && classes == 0, "faults %d %d %d %d %d, %d of another kind", faults[0], faults[1], faults[2], faults[3], faults[4], classes);
    CHECK(gone[0] > 3 && fabsf(gone[1] - gone[0]) < 0.02f * gone[0], "two keys are no faster than one: %.2f m against %.2f m", (double)gone[1], (double)gone[0]);
    CHECK(gone[2] <= gone[0] * 1.02f, "numbers beyond 1 are no faster: %.2f m against %.2f m", (double)gone[2], (double)gone[0]);
    CHECK(gone[3] < 0.05f && s->players[3].yaw == yaw3 && isfinite(s->players[3].body.pos.x) && isfinite(s->players[3].pitch), "what is no number moves nobody: %.2f m", (double)gone[3]);
    CHECK(gone[4] > gone[0] * 1.1f && gone[4] < gone[0] * 2.5f, "a flag of 3 is a flag of 1, sprinting: %.2f m against %.2f m", (double)gone[4], (double)gone[0]);
    sim_destroy(s);
    printf("  inputs: straight %.2f m, two keys %.2f m, 1e30 %.2f m, NaN %.2f m in 1.5 s\n", (double)gone[0], (double)gone[1], (double)gone[2], (double)gone[3]);
}

/* --- orders --- */

typedef struct stage {
    sim *s; driver d;
    vec3 site;
    u32 floor, wall, chest, bench, sorter;
} stage;

/* A floor with a wall across its far edge and a chest behind that wall; a workbench and a sorter on the near side.
 * Player 0 built it all and stands beside the floor, player 1 in front of the middle of the wall, player 2 is a long
 * way off. It is night. */
static u32 put(stage *g, const char *id, vec3 pos) {
    order(&g->d, 0, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .slots = NO_SLOTS });
    tick(g->s, &g->d);
    u32 index = NONE32;
    if (!saw(g->s, EV_PIECE_PLACED, 0, &index)) printf("  %s not built: %s\n", id, told(g->s, 0));
    return index;
}
static void set_stage(stage *g) {
    memset(g, 0, sizeof *g);
    sim *s = g->s = world_flat(13);
    crowd(s, 3);
    s->cheats.no_ai = s->cheats.no_weather = 1;
    g->site = clearing(s, -400, 500, 16);
    const vec3 at = v3_add(g->site, v3(0, 0.1f, 0));
    put_player(s, 0, at.x + 2.6f, at.z + 1.0f); put_player(s, 1, at.x + 1, at.z + 5); put_player(s, 2, at.x + 300, at.z);
    memset(s->players[0].known, 1, (size_t)C.research_count);
    s->players[0].cheats.build_free = 1;
    tick(s, &g->d);
    g->floor = put(g, "foundation_wood", at);
    put(g, "foundation_wood", v3_add(at, v3(0, 0, -3)));
    g->wall = put(g, "wall_wood", v3_add(at, v3(0, 0, -1.5f)));
    g->chest = put(g, "chest_wood", v3_add(at, v3(0, 0, -2.4f)));
    g->bench = put(g, "workbench", v3_add(at, v3(-0.9f, 0, 0.9f)));
    g->sorter = put(g, "sorter", v3_add(at, v3(1.0f, 0, -0.7f)));
    s->players[0].cheats.build_free = 0;
    crew_up(s, &g->d, "Stage hands", (const u32[]){ 0, 1 }, 2);      /* what is tried here is the builder's and the tester's alike */
    s->time = 0.9 * DAY_SECONDS;
    put_player(s, 1, at.x, at.z + 0.5f); s->players[1].body.pos.y = at.y + 0.05f;
    for (int w = 0; w < 2; w++) { look_at(s, &g->d, (u32)w, v3_add(at, v3(0, 1.4f, -1.5f))); kit(s, (u32)w, 5); }
    tick(s, &g->d); tick(s, &g->d);
}

static sim_cmd cmd(cmd_kind kind, u32 a, u32 b, u32 n) { return (sim_cmd){ .kind = (u16)kind, .a = a, .b = b, .n = n, .slots = NO_SLOTS }; }

/* One order to one of two worlds that are alike. It has to be turned away for that reason, in that class, and the
 * world has to go on exactly as the one that never got the order. */
static stage G, H;
static void turned_away(int line, u32 who, sim_cmd c, refusal_reason why) {
    order(&G.d, who, c);
    tick(G.s, &G.d); tick(H.s, &H.d);
    int found = 0, others = 0;
    for (int i = 0; i < G.s->refusal_count; i++) {
        const sim_refusal *x = &G.s->refusals[i];
        if (x->reason == why && x->late == (why >= REFUSE_FIRST_LATE) && x->tick == G.s->tick - 1 && (who >= MAX_PLAYERS ? x->who == NOBODY : x->who == who)) found++; else others++;
    }
    if (found != 1 || others) { printf("%s:%d: order %d: wanted reason %d, got", __FILE__, line, c.kind, why); for (int i = 0; i < G.s->refusal_count; i++) printf(" %d", G.s->refusals[i].reason); printf(" (%s)\n", told(G.s, who)); g_fails++; }
    if (sim_hash(G.s) != sim_hash(H.s)) { printf("%s:%d: order %d was turned away and still changed the world\n", __FILE__, line, c.kind); g_fails++; }
}
#define AWAY(who, c, why) turned_away(__LINE__, who, c, why)
/* And one that has to go through, in both worlds */
static void carried_out(int line, u32 who, sim_cmd c) {
    order(&G.d, who, c); order(&H.d, who, c);
    tick(G.s, &G.d); tick(H.s, &H.d);
    if (G.s->refusal_count) { printf("%s:%d: order %d refused for reason %d (%s)\n", __FILE__, line, c.kind, G.s->refusals[0].reason, told(G.s, who)); g_fails++; }
}
#define DONE(who, c) carried_out(__LINE__, who, c)

static void test_orders(void) {
    set_stage(&G); set_stage(&H);
    sim *s = G.s;
    CHECK(G.floor != NONE32 && G.wall != NONE32 && G.chest != NONE32 && G.bench != NONE32 && G.sorter != NONE32, "the stage: floor %u wall %u chest %u bench %u sorter %u", G.floor, G.wall, G.chest, G.bench, G.sorter);
    CHECK(sim_hash(G.s) == sim_hash(H.s));
    if (g_fails) return;
    const float nan = bits(0x7fc00000u);
    const player *const p = &s->players[1];
    const u32 chest_dev = s->pieces[G.chest].device, bench_dev = s->pieces[G.bench].device, sorter_dev = s->pieces[G.sorter].device;

    /* What no client sends */
    AWAY(1, cmd(CMD_NONE, 0, 0, 0), REFUSE_VALUE);
    AWAY(1, cmd(CMD_COUNT, 0, 0, 0), REFUSE_VALUE);
    AWAY(1, cmd(999, 0, 0, 0), REFUSE_VALUE);
    { sim_cmd c = cmd(CMD_SORT_BAG, 0, 0, 0); c.pos.y = nan; AWAY(1, c, REFUSE_VALUE); }
    { sim_cmd c = cmd(CMD_CLOSE, 0, 0, 0); c.yaw = bits(0x7f800000u); AWAY(1, c, REFUSE_VALUE); }
    AWAY(200, cmd(CMD_SORT_BAG, 0, 0, 0), REFUSE_INDEX);                         /* in nobody's name */
    AWAY(1, cmd(CMD_MOVE_STACK, BAG_SLOTS, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_MOVE_STACK, 0, 100 + WEAR_COUNT, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_MOVE_STACK, 0, 200 + CONTAINER_SLOTS, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_MOVE_STACK, 0, 1, 70000), REFUSE_VALUE);
    AWAY(1, cmd(CMD_DROP_STACK, 0xffffffffu, 0, 1), REFUSE_INDEX);
    AWAY(1, cmd(CMD_USE_ITEM, 99, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_QUICK_MOVE, 150, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_SELECT_HOTBAR, HOTBAR, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_ATTACH_PART, 0, 4000, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_DETACH_PART, 0, STACK_PARTS, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_REPAIR, 41, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_DISMANTLE, 1000000, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_CRAFT, (u32)C.recipe_count, NONE32, 1), REFUSE_INDEX);
    AWAY(1, cmd(CMD_CRAFT, 0, NONE32, 0), REFUSE_VALUE);
    AWAY(1, cmd(CMD_CRAFT, 0, NONE32, MAX_BATCH + 1), REFUSE_VALUE);
    AWAY(1, cmd(CMD_CRAFT, 0, MAX_DEVICES, 1), REFUSE_INDEX);
    { sim_cmd c = cmd(CMD_CRAFT, 0, NONE32, 1); c.slots[3] = (u16)(BAG_SLOTS + C.item_count * (MAX_MATERIALS + 1)); AWAY(1, c, REFUSE_INDEX); }      /* a kind of thing there is not */
    { sim_cmd c = cmd(CMD_CRAFT, 0, NONE32, 1); c.slots[0] = (u16)(BAG_SLOTS + C.material_count); AWAY(1, c, REFUSE_INDEX); }
    { sim_cmd c = cmd(CMD_CRAFT, 0, NONE32, 1); c.slots[5] = NONE16 - 1; AWAY(1, c, REFUSE_INDEX); }
    for (int i = 0; i < C.item_count; i++) {                                    /* and every one there is may be asked for */
        sim_cmd c = cmd(CMD_CRAFT, 0, NONE32, 1);
        item_stack st = stack_make(&C, i, 1, 50);
        c.who = 1; c.slots[0] = stock_wish(&st); st.material = 0; c.slots[1] = stock_wish(&st);
        CHECK(sim_cmd_check(s, &c) == REFUSE_NONE, "%s", C.items[i].id);
    }
    AWAY(1, cmd(CMD_CRAFT_CANCEL, QUEUE_LEN, NONE32, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_RESEARCH, (u32)C.research_count, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_BUILD, (u32)C.piece_count, 0, 0), REFUSE_INDEX);
    { sim_cmd c = cmd(CMD_BUILD, 0, 0, 0); c.pos = v3(WORLD_HALF + 10, 20, 0); AWAY(1, c, REFUSE_VALUE); }
    { sim_cmd c = cmd(CMD_BUILD, 0, 0, 0); c.pos = p->body.pos; c.yaw = 1000; AWAY(1, c, REFUSE_VALUE); }
    { sim_cmd c = cmd(CMD_BUILD, (u32)piece_of("foundation_wood"), 0, 0); c.pos = v3_add(p->body.pos, v3(40, 0, 0)); AWAY(1, c, REFUSE_REACH_FAR); }
    AWAY(1, cmd(CMD_UPGRADE_PIECE, MAX_PIECES, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_USE_PIECE, 0xffffffffu, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_TOGGLE_DEVICE, MAX_DEVICES, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_LINK, bench_dev, MAX_DEVICES + 7, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_LINK, bench_dev, chest_dev, 3), REFUSE_INDEX);
    AWAY(1, cmd(CMD_UNLINK, 70000, 0, 0), REFUSE_INDEX);
    AWAY(1, cmd(CMD_SET_FILTER, chest_dev, (u32)C.item_count, 0), REFUSE_INDEX);

    /* What delay explains: the thing is gone, too far, behind a wall, not open, or the player is dead */
    AWAY(1, cmd(CMD_MOVE_STACK, 0, 200, 0), REFUSE_NOT_OPEN);
    AWAY(1, cmd(CMD_QUICK_MOVE, 205, 0, 0), REFUSE_NOT_OPEN);
    AWAY(1, cmd(CMD_REPAIR_PIECE, (u32)s->piece_top + 5, 0, 0), REFUSE_GONE);
    AWAY(1, cmd(CMD_TOGGLE_DEVICE, (u32)s->device_top + 5, 0, 0), REFUSE_GONE);
    AWAY(1, cmd(CMD_CRAFT, 0, (u32)s->device_top + 5, 1), REFUSE_GONE);
    AWAY(2, cmd(CMD_USE_PIECE, G.bench, 0, 0), REFUSE_REACH);                    /* 300 m away */
    CHECK(!strcmp(told(s, 2), "Too far away"), "%s", told(s, 2));
    AWAY(2, cmd(CMD_REMOVE_PIECE, G.floor, 0, 0), REFUSE_REACH);
    AWAY(2, cmd(CMD_TOGGLE_DEVICE, bench_dev, 0, 0), REFUSE_REACH);
    AWAY(2, cmd(CMD_UNLINK, chest_dev, 0, 0), REFUSE_REACH);
    AWAY(2, cmd(CMD_SET_FILTER, chest_dev, NONE16, 0), REFUSE_REACH);
    AWAY(2, cmd(CMD_LINK, bench_dev, chest_dev, LINK_ITEM), REFUSE_REACH);
    AWAY(2, cmd(CMD_CRAFT, 0, bench_dev, 1), REFUSE_REACH);
    AWAY(2, cmd(CMD_CRAFT_CANCEL, 0, bench_dev, 0), REFUSE_REACH);
    { sim_cmd c = cmd(CMD_BUILD, (u32)piece_of("foundation_wood"), 0, 0); c.pos = v3_add(s->players[2].body.pos, v3(11, 0, 0)); AWAY(2, c, REFUSE_REACH); }
    /* The chest is 3 m away, right behind the wall */
    CHECK(piece_reach(s, 1, G.chest) < 4 && s->pieces[G.wall].pos.z - s->pieces[G.chest].pos.z < 1.5f, "the chest is %.1f m away, %.1f m behind the wall", (double)piece_reach(s, 1, G.chest), (double)(s->pieces[G.wall].pos.z - s->pieces[G.chest].pos.z));
    CHECK(s->pieces[G.wall].pos.z > s->pieces[G.chest].pos.z && s->pieces[G.wall].pos.z < p->body.pos.z, "the wall stands between them");
    AWAY(1, cmd(CMD_USE_PIECE, G.chest, 0, 0), REFUSE_SIGHT);
    CHECK(!strcmp(told(s, 1), "You can't see that from here"), "%s", told(s, 1));
    AWAY(1, cmd(CMD_REMOVE_PIECE, G.chest, 0, 0), REFUSE_SIGHT);
    AWAY(1, cmd(CMD_SET_FILTER, chest_dev, NONE16, 0), REFUSE_SIGHT);
    AWAY(1, cmd(CMD_UNLINK, chest_dev, 0, 0), REFUSE_SIGHT);
    AWAY(1, cmd(CMD_LINK, chest_dev, chest_dev, LINK_ITEM), REFUSE_SIGHT);
    /* Building: a correct client may snap 1.9 m behind what it sees, so the place is further back than that */
    { sim_cmd c = cmd(CMD_BUILD, (u32)piece_of("campfire"), 0, 0); c.pos = v3_add(p->body.pos, v3(0, 0, -6.4f)); AWAY(1, c, REFUSE_SIGHT); }

    /* The same orders where they are in order */
    DONE(1, cmd(CMD_USE_PIECE, G.wall, 0, 0));                                    /* nothing to use, but nothing wrong */
    DONE(1, cmd(CMD_USE_PIECE, G.bench, 0, 0));
    CHECK(p->open_device == bench_dev, "the bench opens: %s", told(s, 1));
    DONE(1, cmd(CMD_TOGGLE_DEVICE, bench_dev, 0, 0));
    DONE(1, cmd(CMD_SORT_BAG, 0, 0, 0));
    DONE(1, cmd(CMD_CLOSE, 0, 0, 0));
    for (int w = 0; w < 2; w++) {                /* around the wall, to the chest */
        sim *x = w ? H.s : G.s; driver *d = w ? &H.d : &G.d;
        put_player(x, 1, x->pieces[G.chest].pos.x + 1.4f, x->pieces[G.chest].pos.z - 0.2f);
        x->players[1].body.pos.y = x->pieces[G.chest].pos.y + 0.05f;
        tick(x, d);
        look_at(x, d, 1, piece_center(x, G.chest));
        tick(x, d); tick(x, d);
    }
    DONE(1, cmd(CMD_USE_PIECE, G.chest, 0, 0));
    CHECK(p->open_container == s->devices[chest_dev].container && p->open_container != NONE32, "the chest opens from its own side: %s", told(s, 1));
    DONE(1, cmd(CMD_MOVE_STACK, 0, 200, 0));
    AWAY(1, cmd(CMD_MOVE_STACK, 0, 200 + 12, 0), REFUSE_NOT_OPEN);                /* the chest has twelve slots */
    DONE(1, cmd(CMD_CLOSE, 0, 0, 0));
    AWAY(1, cmd(CMD_MOVE_STACK, 1, 200, 0), REFUSE_NOT_OPEN);

    /* More in one tick than any hand gives */
    for (int i = 0; i < 100; i++) order(&G.d, 1, cmd(CMD_SELECT_HOTBAR, (u32)i % HOTBAR, 0, 0));
    tick(G.s, &G.d);
    int flood = 0;
    for (int i = 0; i < s->refusal_count; i++) flood += s->refusals[i].reason == REFUSE_FLOOD && !s->refusals[i].late && s->refusals[i].who == 1;
    CHECK(flood == REFUSALS_EACH && s->refusals_lost == 100 - MAX_CMDS_TICK - REFUSALS_EACH && p->hotbar == (MAX_CMDS_TICK - 1) % HOTBAR, "%d listed, %u more counted, hotbar %d", flood, s->refusals_lost, p->hotbar);
    for (int i = 0; i < 20; i++) order(&G.d, 1, cmd(CMD_USE_PIECE, G.chest, 0, 0));
    tick(G.s, &G.d);
    flood = 0;
    for (int i = 0; i < s->refusal_count; i++) flood += s->refusals[i].reason == REFUSE_FLOOD;
    CHECK(flood == REFUSALS_EACH && s->refusals_lost == 100 - MAX_CMDS_TICK - REFUSALS_EACH + 20 - MAX_SIGHT_TICK - REFUSALS_EACH, "orders that need a look: %d listed, %u counted", flood, s->refusals_lost);
    order(&G.d, 1, cmd(CMD_CLOSE, 0, 0, 0));
    tick(G.s, &G.d);
    CHECK(s->refusal_count == 0, "the next tick starts from nothing");

    /* The host's own console is trusted: it connects what no hand reaches. A player's order to do so is not */
    sim_cmd wire = cmd(CMD_LINK, sorter_dev, chest_dev, LINK_ITEM);
    order(&G.d, 2, wire);
    tick(G.s, &G.d);
    CHECK(refused_as(s, 2, REFUSE_REACH) && !saw(s, EV_LINKED, NOBODY, 0));
    wire.trusted = 1;
    order(&G.d, 2, wire);
    tick(G.s, &G.d);
    CHECK(s->refusal_count == 0 && saw(s, EV_LINKED, NOBODY, 0), "the console connects: %s", told(s, 2));

    /* The dead give no orders but one */
    player_damage(s, 1, 100000, DMG_BLUNT, p->body.pos, NOBODY, HARM_NONE, 0);
    tick(G.s, &G.d);
    CHECK(p->life.dead);
    order(&G.d, 1, cmd(CMD_SORT_BAG, 0, 0, 0));
    order(&G.d, 1, cmd(CMD_USE_PIECE, G.chest, 0, 0));
    tick(G.s, &G.d);
    CHECK(s->refusal_count == 2 && s->refusals[0].reason == REFUSE_DEAD && s->refusals[0].late && s->refusals[1].reason == REFUSE_DEAD);
    order(&G.d, 1, cmd(CMD_RESPAWN, 0, 0, 0));
    tick(G.s, &G.d);
    CHECK(!p->life.dead && s->refusal_count == 0);
    /* A sleeper is not woken by what is turned away */
    s->players[0].life.sleeping = 1;
    order(&G.d, 0, cmd(CMD_USE_ITEM, 9999, 0, 0));
    tick(G.s, &G.d);
    CHECK(s->players[0].life.sleeping && refused_as(s, 0, REFUSE_INDEX));
    order(&G.d, 0, cmd(CMD_SORT_BAG, 0, 0, 0));
    tick(G.s, &G.d);
    CHECK(!s->players[0].life.sleeping, "a deed wakes");
    sim_destroy(G.s); sim_destroy(H.s);
    printf("  orders: what no client sends, what delay explains, floods, the console, the dead\n");
}

/* --- 128 people sending anything at all --- */

static void garbage(driver *d, const sim *s) {
    rng *const r = &d->r;
    for (u32 w = 0; w < MAX_PLAYERS; w++) {
        if (rng_below(r, 3) == 0)
            d->in[w] = (sim_input){ bits(rng_u32(r)), bits(rng_u32(r)), bits(rng_u32(r)), bits(rng_u32(r)), (u8)rng_u32(r), (u8)rng_u32(r), (u8)rng_u32(r), (u8)rng_u32(r), (u8)rng_u32(r) };
        else if (rng_below(r, 3) == 0)
            d->in[w] = (sim_input){ rng_range(r, -1, 1), rng_range(r, -1, 1), rng_range(r, -3, 3), rng_range(r, -1, 1), rng_below(r, 2) != 0, rng_below(r, 2) != 0, 0, rng_below(r, 2) != 0, 0 };
        const int many = (int)rng_below(r, 3);
        for (int k = 0; k < many && d->n < (int)COUNT(d->cmd); k++) {
            sim_cmd c;
            for (size_t i = 0; i < sizeof c; i++) ((u8 *)&c)[i] = (u8)rng_u32(r);
            c.trusted = 0;                           /* the one thing a server sets itself */
            c.who = rng_below(r, 16) ? (u8)w : (u8)rng_u32(r);
            /* Mostly a kind there is, and numbers that could be something, or nothing would get past the first check */
            if (rng_below(r, 8)) c.kind = (u16)rng_below(r, CMD_COUNT + 1);
            if (rng_below(r, 2)) c.a = rng_below(r, 4) ? rng_below(r, 260) : rng_below(r, (u32)maxi(s->piece_top, 1));
            if (rng_below(r, 2)) c.b = rng_below(r, 4) ? rng_below(r, 260) : NONE32;
            if (rng_below(r, 2)) c.n = rng_below(r, 120);
            if (rng_below(r, 2)) { c.pos = v3_add(s->players[w].body.pos, v3(rng_range(r, -9, 9), rng_range(r, -2, 3), rng_range(r, -9, 9))); c.yaw = rng_range(r, -4, 4); }
            if (rng_below(r, 2)) for (int i = 0; i < 6; i++) c.slots[i] = rng_below(r, 2) ? NONE16 : (u16)rng_below(r, rng_below(r, 2) ? 50 : 65536);
            d->cmd[d->n++] = c;
        }
    }
}

static u64 run_garbage(int ticks, int token, long *tokens, int *listed, int *early, u32 *lost) {
    sim *s = world_real();
    crowd(s, MAX_PLAYERS);
    vec3 spot[16]; int spots = 0;
    for (int gz = -3; gz <= 3 && spots < 16; gz++) for (int gx = -3; gx <= 3 && spots < 16; gx++) {
        const float x = (float)gx * 420 + 30, z = (float)gz * 420 + 70, h = terrain_height(s->ground, x, z);
        if (h > SEA_LEVEL + 3 && h < 400) spot[spots++] = v3(x, h, z);
    }
    for (int w = 40; w < MAX_PLAYERS && spots; w++) put_player(s, (u32)w, spot[w % spots].x + 2.5f * (float)(w / spots % 4), spot[w % spots].z + 2.5f * (float)(w / spots / 4));
    for (int w = 0; w < MAX_PLAYERS; w++) { kit(s, (u32)w, 9); player_give(s, (u32)w, stack_make(&C, token, 5, 50)); }
    static driver d;
    d = (driver){ .r = rng_seed(99) };
    long before[MAX_ITEMS], now[MAX_ITEMS];
    count_items(s, before);
    *listed = *early = 0;
    int sane = 1;
    for (int t = 0; t < ticks && sane; t++) {
        garbage(&d, s);
        tick(s, &d);
        *listed += s->refusal_count;
        for (int i = 0; i < s->refusal_count; i++) *early += !s->refusals[i].late;
        if (t % 20) continue;
        count_items(s, now);
        sane &= now[token] <= before[token];
        for (int w = 0; w < MAX_PLAYERS && sane; w++) {
            const player *p = &s->players[w];
            sane &= isfinite(p->body.pos.x) && isfinite(p->body.pos.y) && isfinite(p->body.pos.z) && fabsf(p->body.pos.x) < WORLD_HALF + 50 && fabsf(p->body.pos.z) < WORLD_HALF + 50 && p->body.pos.y > -200 && p->body.pos.y < 3000;
            sane &= isfinite(p->yaw) && fabsf(p->pitch) <= 1.56f && p->life.health >= 0 && p->life.health <= 100 && p->hotbar < HOTBAR;
            sane &= p->open_container == NONE32 || p->open_container < MAX_CONTAINERS;
            sane &= p->open_device == NONE32 || p->open_device < MAX_DEVICES;
            if (!sane) printf("  player %d at tick %d: %g %g %g, yaw %g pitch %g, health %g, hotbar %d\n", w, t, (double)p->body.pos.x, (double)p->body.pos.y, (double)p->body.pos.z, (double)p->yaw, (double)p->pitch, (double)p->life.health, p->hotbar);
        }
        sane &= s->piece_top <= MAX_PIECES && s->device_top <= MAX_DEVICES && s->container_top <= MAX_CONTAINERS && s->player_top == MAX_PLAYERS;
    }
    CHECK(sane, "nonsense from outside broke something");
    count_items(s, now);
    tokens[0] = before[token]; tokens[1] = now[token];
    *lost = s->refusals_lost;
    const u64 h = sim_hash(s);
    sim_destroy(s);
    return h;
}

static void test_garbage(void) {
    const int token = C.item_count++;
    C.items[token] = C.items[item_of("stone")];
    snprintf(C.items[token].id, sizeof C.items[token].id, "token");
    C.items[token].kind = ITEM_MISC; C.items[token].material = 0xff; C.items[token].fuel = 0; C.items[token].insight = 0;
    for (int k = 0; k < 4; k++) C.items[token].salvage[k] = (amount){ NONE16, 0 };
    long tokens[2], again[2];
    int listed, early, listed2, early2;
    u32 lost, lost2;
    const double t0 = now_ms();
    const u64 a = run_garbage(500, token, tokens, &listed, &early, &lost);
    const double ms = (now_ms() - t0) / 500;
    const u64 b = run_garbage(500, token, again, &listed2, &early2, &lost2);
    CHECK(a == b && listed == listed2 && lost == lost2, "the same nonsense twice gave two worlds");
    CHECK(tokens[1] <= tokens[0], "%ld tokens became %ld", tokens[0], tokens[1]);
    CHECK(listed > 10000 && early > listed / 2 && lost > 0, "%d refusals listed, %d of them never honest, %u beyond the list", listed, early, lost);
    printf("  128 people, 500 ticks of anything at all: %d refusals listed (%d never honest), %u more counted, %ld of %ld tokens left, %.2f ms per tick\n", listed, early, lost, tokens[1], tokens[0], ms);
    C.item_count--;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_dice();
    test_inputs();
    test_orders();
    test_garbage();
    remove(SAVE); remove(SAVE ".1"); remove(SAVE ".2"); remove(SAVE ".3");
    printf("check: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
