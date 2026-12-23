/* What others see of somebody: looks, emotes, sitting, lying, blows, running and swimming, through a server and two
 * clients. Bob's copy has to show Ada as the server knows her, a tenth of a second late, and the fields must cost nothing
 * while nothing happens. */
#include "online_fixture.h"
#include "ui/online_data.h"

static online O;
static sim *S, *wa, *wb;
static int A, B; static u32 pa, pb;

static void stand(u32 who, float x, float z) { put_player(S, who, x, z); online_run(&O, 40); }
static void send(int c, cmd_kind kind, u32 a) { O.cmd[c] = (sim_cmd){ .kind = kind, .a = a, .slots = NO_SLOTS }; O.has_cmd[c] = 1; online_run(&O, 30); }
static u32 put(const char *id, float x, float z, float yaw) {
    const vec3 at = v3(x, 20, z);
    const int n = S->piece_top;
    S->players[pa].cheats.build_free = 1;
    const vec3 was = S->players[pa].body.pos;
    put_player(S, pa, x + 2, z + 2);
    sim_cmd c = { .kind = CMD_BUILD, .who = (u8)pa, .trusted = 1, .a = (u32)piece_of(id), .pos = at, .yaw = yaw, .slots = NO_SLOTS };
    static sim_input in[MAX_PLAYERS];
    sim_tick(S, in, MAX_PLAYERS, &c, 1);
    S->players[pa].body.pos = was;
    online_run(&O, 60);
    for (int i = 0; i < maxi(n + 1, S->piece_top); i++) if (S->pieces[i].used && S->pieces[i].def == piece_of(id) && v3_dist(S->pieces[i].pos, at) < 0.2f) return (u32)i;
    CHECK(0, "%s was not built: %s", id, told(S, pa));
    return NONE32;
}
/* Does Bob see Ada as she is? And she herself? */
static void same(const char *when) {
    const player *const p = &S->players[pa], *const own = &wa->players[pa], *const seen = &wb->players[pa];
    CHECK(seen->look == p->look && own->look == p->look, "%s: looks %u, seen as %u, by herself as %u", when, p->look, seen->look, own->look);
    CHECK(seen->doing == p->doing && own->doing == p->doing && (!p->doing || (seen->doing_arg == p->doing_arg && own->doing_arg == p->doing_arg)), "%s: does %d/%d, seen %d/%d, herself %d/%d", when, p->doing, p->doing_arg, seen->doing, seen->doing_arg, own->doing, own->doing_arg);
    CHECK(seen->hits == p->hits && own->hits == p->hits && seen->hit_from == p->hit_from && own->hit_from == p->hit_from, "%s: blows %d from %d, seen %d from %d", when, p->hits, p->hit_from, seen->hits, seen->hit_from);
    CHECK(seen->life.sleeping == p->life.sleeping && own->life.sleeping == p->life.sleeping && seen->in_water == p->in_water, "%s: asleep %d, seen %d", when, p->life.sleeping, seen->life.sleeping);
    if (p->doing) {
        const float real = (float)(S->tick - p->doing_since) / SIM_HZ, his = (float)(i64)(wb->tick - seen->doing_since) / SIM_HZ, hers = (float)(i64)(wa->tick - own->doing_since) / SIM_HZ;
        CHECK(fabsf(real - his) < 0.35f && fabsf(real - hers) < 0.35f, "%s: begun %.2f s ago, he says %.2f, she %.2f", when, (double)real, (double)his, (double)hers);
    }
    CHECK(v3_dist(own->body.pos, p->body.pos) < 0.1f && v3_dist(seen->body.pos, p->body.pos) < 0.15f, "%s: she is %.2f m off, he sees her %.2f m off", when, (double)v3_dist(own->body.pos, p->body.pos), (double)v3_dist(seen->body.pos, p->body.pos));
    if (player_rests(p)) CHECK(fabsf(remainderf(seen->yaw - p->seat_yaw, 2 * PI_F)) < 0.01f && fabsf(remainderf(own->seat_yaw - p->seat_yaw, 2 * PI_F)) < 0.01f, "%s: faces %.2f, seen %.2f", when, (double)p->seat_yaw, (double)seen->yaw);
}

/* A line of chat from Ada, as Bob's screen takes it: her mouth moves for as long as the line takes, on his copy and on hers.
 * Once he has muted her it stays shut. This is app/online.c's loop without the drawing. */
static chat_log logs[2]; static talkers faces[2]; static social_book books[2];
static float clock_now(void) { return (float)O.ticks / SIM_HZ; }
static void listen(int c) {
    for (proto_chat m; client_chat_next(O.cl[c], &m);) {
        const proto_roster *const r = m.kind == CHAT_SERVER ? 0 : client_player(O.cl[c], m.from);
        if (m.kind == CHAT_SERVER || r) chat_hear(&logs[c], &faces[c], &books[c], m.kind == CHAT_CREW ? TALK_CREW : m.kind == CHAT_SERVER ? TALK_NEWS : TALK_ALL, r ? m.from : NOBODY, r ? r->id : 0, r ? r->name : "", m.text, m.from == client_me(O.cl[c]), clock_now());
    }
}
/* How long her mouth moves on each screen after she said it */
static void said(const char *text, float *hers, float *his) {
    int n[2] = { 0 };
    CHECK(!client_say(O.cl[A], CHAT_ALL, text));
    for (int i = 0; i < 10 * SIM_HZ; i++) {
        online_step(&O);
        listen(A); listen(B);
        n[0] += talk_left(&faces[A], pa, clock_now()) > 0; n[1] += talk_left(&faces[B], pa, clock_now()) > 0;
        CHECK(!talk_left(&faces[A], pb, clock_now()) && !talk_left(&faces[B], pb, clock_now()), "Bob said nothing");
    }
    *hers = (float)n[0] / SIM_HZ; *his = (float)n[1] / SIM_HZ;
}
static void talking(void) {
    static const struct { const char *text; float seconds; } lines[] = { { "Hi", 1.5f }, { "Who has seen my hatchet? It was in the crate.", 45 * 0.06f },
        { "I went to the drowned town yesterday, found two batteries and a radio, and then the tide came in, so I spent the night on a roof.", 6 } };
    memset(logs, 0, sizeof logs); memset(faces, 0, sizeof faces);
    for (int c = 0; c < 2; c++) book_reset(&books[c], PROTO_PORT);
    listen(A); listen(B);
    float hers, his;
    for (size_t i = 0; i < COUNT(lines); i++) {
        said(lines[i].text, &hers, &his);
        CHECK(fabsf(hers - lines[i].seconds) < 0.05f && fabsf(his - lines[i].seconds) < 0.05f, "\"%s\": %.2f s on her screen, %.2f on his, not %.2f", lines[i].text, (double)hers, (double)his, (double)lines[i].seconds);
    }
    const proto_roster *const ada = client_player(O.cl[B], pa);
    CHECK(ada != 0);
    if (!ada) return;
    const u32 before = logs[B].total;
    book_mute(&books[B], ada->id, ada->name, 1);
    said("Can you hear me now?", &hers, &his);
    CHECK(hers > 1.4f && his == 0 && logs[B].total == before, "muted: %.2f s on her screen, %.2f on his", (double)hers, (double)his);
    book_mute(&books[B], ada->id, ada->name, 0);
    said("And now?", &hers, &his);
    CHECK(his > 1.4f, "no longer muted");
}

/* Ada strikes four times and more in a row, waits, and strikes again. Every blow has its number in its row, and her
 * screen and Bob's are told the one the server gave it: by that number each picks the swing it shows. */
static void blows(void) {
    enum { MOST = 24 };
    sim *const view[3] = { S, wa, wb };
    static const char *const whose[3] = { "the server", "her screen", "his screen" };
    u32 heard[3][MOST]; int n[3] = { 0 }, first = 0;
    S->players[pa].bag[S->players[pa].hotbar % HOTBAR] = EMPTY_STACK;         /* bare hands */
    online_run(&O, 30);
    for (int row = 0; row < 2; row++) {
        for (int i = 0; i < 12 * SIM_HZ; i++) {
            O.in[A].attack = i < 8 * SIM_HZ && n[0] < (row ? first + 2 : 4);
            online_step(&O);
            for (int v = 0; v < 3; v++) for (int k = 0; k < view[v]->event_count; k++) {
                const sim_event *const e = &view[v]->events[k];
                if (e->kind == EV_SWING && e->who == pa && n[v] < MOST) heard[v][n[v]++] = e->index;
            }
        }
        if (!row) first = n[0];
    }
    CHECK(first >= 4 && n[0] >= first + 2, "%d blows, then %d", first, n[0] - first);
    for (int v = 0; v < 3; v++) {
        CHECK(n[v] == n[0], "%s heard of %d blows, not %d", whose[v], n[v], n[0]);
        for (int i = 0; i < mini(n[v], n[0]); i++) {
            const u32 want = (u32)(i < first ? i : i - first);
            CHECK(heard[v][i] == want, "blow %d: %s has number %u in its row, not %u", i, whose[v], heard[v][i], want);
        }
    }
    O.in[A] = (sim_input){ 0 };
}

static void play(float delay, float loss) {
    const net_link wire = { .delay_ms = delay, .jitter_ms = loss > 0 ? 10 : 0, .loss = loss };
    sec_identity key; const u8 seed[32] = { 0, 0, 77 };
    sec_identity_from_seed(&key, seed);
    online_start(&O, world_flat(ON_SEED), &wire, (server_config){ .admins = (const u8 (*)[SEC_KEY])key.pk, .admin_count = 1 });
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); exit(1); }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    wa = O.world[A]; wb = O.world[B];
    S->cheats.no_ai = S->cheats.no_weather = 1;
    S->time = floor(S->time / DAY_SECONDS) * DAY_SECONDS;
    while (day_fraction(S->time) > 0.1f && day_fraction(S->time) < 0.9f) S->time += 60;      /* night */
    player *const ada = &S->players[pa];
    put_player(S, pa, 200, 200); put_player(S, pb, 206, 200);
    online_run(&O, 2 * SIM_HZ);
    CHECK(ada->look == sim_look_of(O.cid[A].pk) && S->players[pb].look == sim_look_of(O.cid[B].pk), "the look comes from the key alone, on any server");
    same("standing");
    talking();
    blows();

    send(A, CMD_EMOTE, EMOTE_CHEER); same("cheering");
    CHECK(ada->doing == DOING_EMOTE && ada->doing_arg == EMOTE_CHEER);
    online_run(&O, 4 * SIM_HZ); same("done cheering");
    CHECK(!ada->doing);
    for (u32 e = EMOTE_SALUTE; e < EMOTE_COUNT; e++) {         /* the later ones cross the wire like the first */
        send(A, CMD_EMOTE, e); online_run(&O, SIM_HZ); same(emote_names[e]);
        CHECK(ada->doing == DOING_EMOTE && ada->doing_arg == e, "%s", emote_names[e]);
    }
    send(A, CMD_EMOTE, EMOTE_SIT); online_run(&O, 5 * SIM_HZ); same("on the ground");
    CHECK(player_rests(ada));
    /* Two minutes and more: sixteen bits of a tick are 18 minutes, the server never has to say it again */
    server_stats st, st2;
    server_get_stats(O.sv, &st);
    online_run(&O, 10 * SIM_HZ);
    server_get_stats(O.sv, &st2);
    printf("  %3.0f ms, %.0f%% loss: 10 s of sitting: %llu messages with one's looks\n", (double)delay, (double)loss * 100, (unsigned long long)(st2.own_parts[8] - st.own_parts[8]));
    CHECK(st2.own_parts[8] == st.own_parts[8], "nothing changed, nothing is told");
    O.in[A].move_z = -1; online_run(&O, 40); O.in[A] = (sim_input){ 0 }; online_run(&O, 40);
    CHECK(!ada->doing); same("up from the ground");

    /* A chair */
    const u32 chair = put("chair", 210, 200, 0.7f);
    stand(pa, 210, 201.2f); same("at the chair");
    const vec3 stood = ada->body.pos;
    send(A, CMD_USE_PIECE, chair); online_run(&O, 30); same("on the chair");
    CHECK(ada->doing == DOING_SIT && ada->seat == chair + 1);
    O.in[A].yaw = 1; online_run(&O, 60); same("on the chair, looking round"); O.in[A].yaw = 0;
    stand(pb, 210, 198.9f);
    send(B, CMD_USE_PIECE, chair);
    CHECK(!S->players[pb].doing && ada->doing == DOING_SIT, "taken");
    O.in[A].jump = 1; online_run(&O, 3); O.in[A] = (sim_input){ 0 }; online_run(&O, 70);
    CHECK(!ada->doing && v3_dist(ada->body.pos, stood) < 0.3f, "%.2f m from where she stood", (double)v3_dist(ada->body.pos, stood)); same("up from the chair");
    /* Hit on the chair, from her right */
    online_run(&O, 2 * SIM_HZ);
    stand(pa, 210, 201.2f);
    send(A, CMD_USE_PIECE, chair);
    CHECK(ada->doing == DOING_SIT);
    player_hurt(S, pa, 5, v3_add(ada->body.pos, v3(cosf(ada->seat_yaw), 0, -sinf(ada->seat_yaw))), HARM_NONE);
    CHECK(ada->hit_from == 1);
    online_run(&O, 60);
    CHECK(!ada->doing); same("struck");

    /* A bed */
    const u32 bed = put("bed", 214, 200, 0);
    S->players[pa].cheats.build_free = 0;
    stand(pa, 215.3f, 200);
    ada->life.body_temp = 37;
    S->players[pa].worn[WEAR_TORSO] = stack_make(&C, content_find_item(&C, "coat_fur"), 1, 50);      /* under the open sky it takes one */
    const vec3 beside = ada->body.pos;
    send(A, CMD_USE_PIECE, bed); online_run(&O, 30);
    CHECK(ada->life.sleeping && ada->doing == DOING_LIE && ada->doing_arg == 1, "asleep %d, %s", ada->life.sleeping, told(S, pa)); same("in bed");
    send(A, CMD_SLEEP, 0); online_run(&O, 30);
    CHECK(!ada->life.sleeping && !ada->doing && v3_dist(ada->body.pos, beside) < 0.1f); same("out of bed");

    /* Running */
    O.in[A] = (sim_input){ .move_z = -1, .sprint = 1 }; online_run(&O, 60);
    CHECK(ada->sprinting && wb->players[pa].sprinting && wa->players[pa].sprinting, "running is seen");
    O.in[A] = (sim_input){ 0 }; online_run(&O, 60); same("standing again");
    /* Swimming: the sea rises over the plain */
    S->weather.flood = 20 - SEA_LEVEL + 1.2f; S->cheats.no_weather = 1;
    online_run(&O, 60);
    CHECK(S->players[pa].in_water && wb->players[pa].in_water, "in the water %d, seen %d", S->players[pa].in_water, wb->players[pa].in_water);
    send(A, CMD_EMOTE, EMOTE_WAVE);
    CHECK(!ada->doing, "nobody waves swimming");
    S->weather.flood = 0; online_run(&O, 120);

    /* Another look: for admins */
    client_admin(O.cl[B], "looks 77"); online_run(&O, 60);
    CHECK(S->players[pb].look == sim_look_of(O.cid[B].pk));
    client_admin(O.cl[A], "looks 77"); online_run(&O, 60);
    CHECK(ada->look == look_make(look_of(77))); same("another face");
    client_admin(O.cl[A], "looks 0"); online_run(&O, 60);
    CHECK(ada->look == sim_look_of(O.cid[A].pk)); same("her own face again");
    /* Emotes as fast as the line carries them: a few get through, the rest are dropped at the door */
    server_get_stats(O.sv, &st);
    for (int i = 0; i < 300; i++) { O.cmd[B] = (sim_cmd){ .kind = CMD_EMOTE, .a = (u32)i % 2, .slots = NO_SLOTS }; O.has_cmd[B] = 1; online_step(&O); }
    server_get_stats(O.sv, &st2);
    CHECK(client_state_of(O.cl[B]) == CL_PLAYING && st2.commands - st.commands <= 12, "%llu of 300 emotes in five seconds", (unsigned long long)(st2.commands - st.commands));
    online_end(&O);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (sec_init()) { printf("no cryptography\n"); return 1; }
    play(0, 0);
    play(60, 0.04f);
    if (g_fails) printf("%d failed\n", g_fails); else printf("online doing ok\n");
    return g_fails != 0;
}
