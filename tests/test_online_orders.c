/* The orders that came with protocol 5, sent by a client and judged by the server like their neighbours: filling a
 * vessel at open water, the second click that takes away what others rest on, emotes and seats, and picking up. The dead
 * do none of it, nothing works from afar or on what is another's, and more than hands can do is dropped at the door. */
#include "online_fixture.h"

static online O;
static sim *S;
static int A, B; static u32 pa, pb;
static char said[3][96];        /* the last thing Ada was told on the server, at hers, and Bob on the server */
static int refused[2][32];      /* how often each of the two was refused for each reason */

static void run(int ticks) {
    for (int t = 0; t < ticks; t++) {
        online_step(&O);
        for (int i = 0; i < S->event_count; i++) {
            const sim_event *const e = &S->events[i];
            if (e->kind == EV_MESSAGE && (e->to == pa || e->to == pb)) snprintf(said[e->to == pa ? 0 : 2], sizeof said[0], "%s", e->text);
        }
        const sim *const wa = O.world[A];
        for (int i = 0; wa && i < wa->event_count; i++) if (wa->events[i].kind == EV_MESSAGE) snprintf(said[1], sizeof said[1], "%s", wa->events[i].text);
        for (int i = 0; i < S->refusal_count; i++) if ((S->refusals[i].who == pa || S->refusals[i].who == pb) && S->refusals[i].reason < 32) refused[S->refusals[i].who == pb][S->refusals[i].reason]++;
    }
}
static void quiet(void) { memset(said, 0, sizeof said); memset(refused, 0, sizeof refused); }
/* What a client asks for, and half a second for the answer to come back */
static void ask(int c, sim_cmd m) { for (int i = 0; i < 6; i++) m.slots[i] = NONE16; O.cmd[c] = m; O.has_cmd[c] = 1; run(30); }
static void to(int c, vec3 at, vec3 look) {
    const u32 who = c == A ? pa : pb;
    put_player(S, who, at.x, at.z);
    run(40);
    const vec3 d = v3_sub(look, player_eye(S, who));
    O.in[c] = (sim_input){ .yaw = atan2f(-d.x, -d.z), .pitch = atan2f(d.y, hypotf(d.x, d.z)) };
    run(20);
}
static void start(server_config cfg) {
    const net_link wire = { .delay_ms = 40, .jitter_ms = 10, .loss = 0.02f };
    online_start(&O, world_flat(ON_SEED), &wire, cfg);
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); exit(1); }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    put_player(S, pa, 700, 700); put_player(S, pb, 720, 700);
    run(SIM_HZ);
    quiet();
}
/* The console on the server's side puts a piece there as `who`'s */
static u32 put(u32 who, const char *id, vec3 at) {
    sim_cmd c = { .kind = CMD_BUILD, .who = (u8)who, .trusted = 1, .a = (u32)piece_of(id), .pos = at, .slots = NO_SLOTS };
    static sim_input in[MAX_PLAYERS];
    u32 index = NONE32;
    player *const p = &S->players[who];
    const vec3 stood = p->body.pos;
    const u8 free_ = p->cheats.build_free;
    memset(p->known, 1, (size_t)C.research_count);
    p->cheats.build_free = 1; p->body.pos = v3_add(at, v3(2.4f, 0.05f, 2.4f));
    sim_tick(S, in, MAX_PLAYERS, &c, 1);
    p->cheats.build_free = free_; p->body.pos = stood;
    if (!saw(S, EV_PIECE_PLACED, who, &index)) printf("  %s not put: %s\n", id, told(S, who));
    return index;
}
/* Water in the flat world, the same on the server and in both copies: 40 m square around a point, knee deep */
static void pond(float x, float z, int salt) {
    sim *const all[3] = { S, O.world[A], O.world[B] };
    const float cell = 2 * WORLD_HALF / (float)(TERRAIN_N - 1);
    for (int k = 0; k < 3; k++)
        for (int iz = 0; iz < TERRAIN_N; iz++) for (int ix = 0; ix < TERRAIN_N; ix++) {
            const float wx = ((float)ix - TERRAIN_N / 2.0f) * cell, wz = ((float)iz - TERRAIN_N / 2.0f) * cell;
            if (fabsf(wx - x) > 20 || fabsf(wz - z) > 20) continue;
            all[k]->ground->height[iz * TERRAIN_N + ix] = SEA_LEVEL - 0.4f;
            if (salt) all[k]->ground->biome[iz * TERRAIN_N + ix] = BIOME_COAST;
        }
}
static u64 dropped(void) { server_stats st; server_get_stats(O.sv, &st); return st.commands_refused; }

/* --- a vessel at open water --- */
static void test_water(void) {
    start((server_config){ 0 });
    const sim *const wa = O.world[A];
    player *const ada = &S->players[pa];
    const int bag = item_of("water_bag"), water = item_of("dirty_water"), holds = C.items[bag].holds;
    pond(900, 700, 0); pond(1000, 700, 1);
    for (int i = 0; i < BAG_SLOTS; i++) ada->bag[i] = EMPTY_STACK;
    ada->bag[0] = stack_make(&C, bag, 1, 50);
    ask(A, (sim_cmd){ .kind = CMD_SELECT_HOTBAR, .a = 0 });
    to(A, v3(900, 0, 700), v3(900.8f, SEA_LEVEL, 700));
    CHECK(holds > 0 && ada->hotbar == 0 && water_ahead(S, pa, 0) == WATER_FRESH && water_ahead(wa, pa, 0) == WATER_FRESH, "she stands in a pond with a bag for %d, there and at hers: %d %d", holds, water_ahead(S, pa, 0), water_ahead(wa, pa, 0));
    const u64 none = dropped();
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(slots_count(ada->bag, BAG_SLOTS, water) == holds && slots_count(wa->players[pa].bag, BAG_SLOTS, water) == holds, "filled: %d on the server, %d at hers", slots_count(ada->bag, BAG_SLOTS, water), slots_count(wa->players[pa].bag, BAG_SLOTS, water));
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(slots_count(ada->bag, BAG_SLOTS, water) == holds && !strcmp(said[0], "It is full") && !strcmp(said[1], "It is full"), "no more than it holds: %d, told '%s', hears '%s'", slots_count(ada->bag, BAG_SLOTS, water), said[0], said[1]);
    /* as fast as the line carries it, and pouring it out in between: never more than the bag holds, most asked for nothing */
    for (int t = 0; t < 10 * SIM_HZ; t++) {
        if (t % 7 == 0) for (int i = 1; i < BAG_SLOTS; i++) ada->bag[i] = EMPTY_STACK;
        O.cmd[A] = (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS }; O.has_cmd[A] = 1;
        run(1);
        CHECK(slots_count(ada->bag, BAG_SLOTS, water) <= holds, "%d in a bag for %d", slots_count(ada->bag, BAG_SLOTS, water), holds);
        if (g_fails) break;
    }
    const u64 flood = dropped() - none;
    CHECK(none == 0 && flood > 5 * SIM_HZ && flood < 10 * SIM_HZ, "ten seconds of E sixty times a second: %llu of 600 dropped at the door", (unsigned long long)flood);
    run(3 * SIM_HZ);
    /* the sea */
    for (int i = 1; i < BAG_SLOTS; i++) ada->bag[i] = EMPTY_STACK;
    to(A, v3(1000, 0, 700), v3(1000.8f, SEA_LEVEL, 700));
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(!slots_count(ada->bag, BAG_SLOTS, water) && !strcmp(said[0], "Salt water") && !strcmp(said[1], "Salt water"), "at the sea: %d, told '%s', hears '%s'", slots_count(ada->bag, BAG_SLOTS, water), said[0], said[1]);
    /* dry land, with the pond 30 m off */
    to(A, v3(850, 0, 700), v3(850.8f, 19, 700));
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(!slots_count(ada->bag, BAG_SLOTS, water), "no water from dry land");
    /* and not by the dead */
    to(A, v3(900, 0, 700), v3(900.8f, SEA_LEVEL, 700));
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    run(30);
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(ada->life.dead && !slots_count(ada->bag, BAG_SLOTS, water) && refused[0][REFUSE_DEAD] == 1, "the dead fill nothing: refused %d times", refused[0][REFUSE_DEAD]);
    online_end(&O);
}

/* --- the second click --- */
static void test_removal(void) {
    start((server_config){ 0 });
    const sim *const wa = O.world[A], *const wb = O.world[B];
    player *const ada = &S->players[pa], *const bob = &S->players[pb];
    const vec3 at = v3(700, 20, 690);
    const u32 floor_ = put(pa, "foundation_wood", at), wall = put(pa, "wall_wood", v3_add(at, v3(0, 0, -1.5f)));
    CHECK(floor_ != NONE32 && wall != NONE32 && build_rests(S, floor_) == 1, "a floor of hers with a wall on it: %u %u, %d rest on it", floor_, wall, floor_ != NONE32 ? build_rests(S, floor_) : -1);
    if (floor_ == NONE32 || wall == NONE32) { online_end(&O); return; }
    const vec3 mid = v3_add(S->pieces[floor_].pos, v3(0, 0.1f, 0));
    run(SIM_HZ);
    CHECK(wa->pieces[floor_].used && wb->pieces[wall].used && build_rests(wa, floor_) == 1, "her copy counts the same: %d", build_rests(wa, floor_));
    /* from where no hand reaches: nothing, however often */
    to(A, v3(at.x, 0, at.z + 12), mid);
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && !ada->tear_until && refused[0][REFUSE_REACH] == 2, "from 12 m: refused %d times", refused[0][REFUSE_REACH]);
    /* Bob, whose it is not: no warning, no first click, and his click is not her second */
    to(B, v3(at.x + 0.5f, 0, at.z + 3), mid);
    to(A, v3(at.x, 0, at.z + 3), mid);
    quiet();
    ask(B, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && !bob->tear_until && !strcmp(said[2], "This is not yours"), "Bob is told '%s'", said[2]);
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && S->pieces[wall].used && ada->tear == floor_ && ada->tear_until > S->tick && strstr(said[0], "rests on this") && !strcmp(said[0], said[1]),
          "her first click warns: told '%s', hears '%s'", said[0], said[1]);
    ask(B, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    ask(B, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && S->pieces[wall].used, "his clicks after her warning take nothing");
    /* too late is a first click again */
    run((TEAR_SECONDS + 1) * SIM_HZ);
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && strstr(said[0], "rests on this"), "six seconds later she is warned again: '%s'", said[0]);
    /* not by the dead, warned or not */
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    run(20);
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    CHECK(S->pieces[floor_].used && refused[0][REFUSE_DEAD] == 1, "the dead take nothing apart");
    ask(A, (sim_cmd){ .kind = CMD_RESPAWN });
    to(A, v3(at.x, 0, at.z + 3), mid);
    /* and in time it goes, and what rested on it with it, on every copy */
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor_ });
    run(4 * SIM_HZ);
    CHECK(!S->pieces[floor_].used && !S->pieces[wall].used && !wa->pieces[floor_].used && !wa->pieces[wall].used && !wb->pieces[floor_].used && !wb->pieces[wall].used, "both gone everywhere: %d %d on the server", S->pieces[floor_].used, S->pieces[wall].used);
    online_end(&O);
}

/* --- emotes, seats and what lies on the ground --- */
static void test_doing(void) {
    start((server_config){ 0 });
    player *const ada = &S->players[pa], *const bob = &S->players[pb];
    const vec3 at = v3(700, 20, 690);
    const u32 chair = put(pb, "chair", at);
    CHECK(chair != NONE32);
    if (chair == NONE32) { online_end(&O); return; }
    const vec3 seat = v3_add(S->pieces[chair].pos, v3(0, 0.4f, 0));
    run(SIM_HZ);
    /* an emote that does not exist, a seat out of reach */
    ask(A, (sim_cmd){ .kind = CMD_EMOTE, .a = EMOTE_COUNT });
    CHECK(!ada->doing && refused[0][REFUSE_INDEX] == 1, "an emote past the last: refused %d times", refused[0][REFUSE_INDEX]);
    to(A, v3(at.x, 0, at.z + 12), seat);
    ask(A, (sim_cmd){ .kind = CMD_USE_PIECE, .a = chair });
    CHECK(!ada->doing && !ada->seat && refused[0][REFUSE_REACH] == 1, "a chair 12 m away: refused %d times", refused[0][REFUSE_REACH]);
    /* Bob's chair is Bob's: she is told so and stays on her feet, he sits, and she sees him sit */
    to(A, v3(at.x, 0, at.z + 1.3f), seat);
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_USE_PIECE, .a = chair });
    CHECK(!ada->doing && !ada->seat && !strcmp(said[0], "Locked") && !strcmp(said[1], "Locked"), "another's chair: doing %d, told '%s', hears '%s'", ada->doing, said[0], said[1]);
    to(B, v3(at.x + 1.3f, 0, at.z), seat);
    ask(B, (sim_cmd){ .kind = CMD_USE_PIECE, .a = chair });
    CHECK(bob->doing == DOING_SIT && bob->seat == chair + 1 && O.world[A]->players[pb].doing == DOING_SIT, "he sits: %d on the server, %d at hers", bob->doing, O.world[A]->players[pb].doing);
    /* the dead neither wave nor sit */
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    run(20);
    quiet();
    ask(A, (sim_cmd){ .kind = CMD_EMOTE, .a = EMOTE_WAVE });
    ask(A, (sim_cmd){ .kind = CMD_USE_PIECE, .a = chair });
    CHECK(ada->life.dead && ada->doing != DOING_EMOTE && ada->doing != DOING_SIT && !ada->seat && refused[0][REFUSE_DEAD] == 2, "dead: refused %d times", refused[0][REFUSE_DEAD]);
    ask(A, (sim_cmd){ .kind = CMD_RESPAWN });

    /* what lies on the ground: the hand is forgiving about where one looks, not about how far it is */
    const int plank = item_of("plank");
    for (int i = 0; i < BAG_SLOTS; i++) ada->bag[i] = EMPTY_STACK;
    const vec3 lies = v3(760, 20.1f, 700);
    drop_spawn(S, stack_make(&C, plank, 10, 50), lies, v3(0, 0, 0));
    to(A, v3(lies.x, 0, lies.z + 6), lies);
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(!slots_count(ada->bag, BAG_SLOTS, plank), "from 6 m nothing is picked up");
    to(A, v3(lies.x, 0, lies.z + 1.5f), v3_add(lies, v3(0.25f, 0.1f, 0)));
    ask(A, (sim_cmd){ .kind = CMD_INTERACT });
    CHECK(slots_count(ada->bag, BAG_SLOTS, plank) == 10 && slots_count(O.world[A]->players[pa].bag, BAG_SLOTS, plank) == 10, "from beside it, looking a hand's width past: %d", slots_count(ada->bag, BAG_SLOTS, plank));
    online_end(&O);
}

/* Who looks at a device on pipes is told its water network's numbers, as building mode shows them alone */
static void test_pipes(void) {
    start((server_config){ 0 });
    const vec3 at = v3(700, 20, 660);
    const u32 tank = put(pa, "water_tank", at), rain = put(pa, "rain_collector", v3_add(at, v3(4, 0, 0)));
    CHECK(tank != NONE32 && rain != NONE32, "a tank and a rain collector");
    if (tank == NONE32 || rain == NONE32) { online_end(&O); return; }
    const u32 dt = S->pieces[tank].device, dr = S->pieces[rain].device;
    to(A, v3_add(at, v3(1, 0, 3)), piece_center(S, tank));
    to(B, v3_add(at, v3(40, 0, 0)), v3_add(at, v3(80, 1, 0)));
    own_pipes w;
    CHECK(client_pipes(O.cl[A], dt, &w) && !w.stored && w.capacity == (u32)network_info(S, dt, LINK_WATER).capacity && !client_pipes(O.cl[A], dr, &w), "a tank alone is its own network: %u l", w.capacity);
    ask(A, (sim_cmd){ .kind = CMD_LINK, .a = dr, .b = dt, .n = LINK_WATER });
    CHECK(S->devices[dt].water_net != NONE16 && S->devices[dt].water_net == S->devices[dr].water_net, "piped: %s", told(S, pa));
    S->devices[dt].water_stored = 37.4f;
    run(SIM_HZ);
    const net_info n = network_info(S, dt, LINK_WATER);
    CHECK(S->players[pa].target.kind == BODY_PIECE && S->players[pa].target.index == tank, "she looks at the tank: %d/%u", S->players[pa].target.kind, S->players[pa].target.index);
    CHECK(client_pipes(O.cl[A], dt, &w) && w.stored == (u32)n.stored && w.stored >= 37 && w.capacity == (u32)n.capacity && w.capacity > 0 && w.made == (u32)(n.made * 10 + 0.5f) && w.dirty == (u32)(device_water_dirty(S, dt) != 0),
          "the tank's pipes at hers: device %u of %u, %u of %u l, %u made, dirty %u; the server has %.1f of %.0f", w.dev, dt, w.stored, w.capacity, w.made, w.dirty, (double)n.stored, (double)n.capacity);
    CHECK(!client_pipes(O.cl[B], dt, &w) && w.dev == NONE32, "Bob looks elsewhere and is told nothing");
    /* at rest nothing more is sent; a litre more is one small message */
    client_stats before, after;
    client_get_stats(O.cl[A], &before);
    run(5 * SIM_HZ);
    client_get_stats(O.cl[A], &after);
    const u64 still = after.own - before.own;
    S->devices[dt].water_stored += 1.2f;
    run(SIM_HZ);
    client_get_stats(O.cl[A], &before);
    CHECK(client_pipes(O.cl[A], dt, &w) && w.stored == (u32)network_info(S, dt, LINK_WATER).stored, "a litre more is told: %u", w.stored);
    printf("  pipes: %d own messages in five seconds of looking at a still tank, %d for a litre more\n", (int)still, (int)(before.own - after.own));
    CHECK(still == 0 && before.own - after.own <= 2, "told on change only");
    to(A, v3_add(at, v3(1, 0, 3)), v3_add(at, v3(1, 30, 40)));
    run(SIM_HZ);
    CHECK(!client_pipes(O.cl[A], dt, &w) && w.dev == NONE32, "she looks away: nothing is held to be true any more");
    online_end(&O);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_water();
    test_removal();
    test_doing();
    test_pipes();
    if (g_fails) printf("%d failed\n", g_fails); else printf("online orders ok\n");
    return g_fails != 0;
}
