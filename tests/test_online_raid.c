/* A raid on a server, as the clients are told of it: the warning with its countdown, the waves and each of the three
 * ends reach whoever it concerns (the base's own people wherever they are, anybody near), in a handful of messages, and
 * who is far off and no part of it learns neither of the raid nor where the base is. */
#include "online_fixture.h"

static online O;
static sim *S;
static int A, B; static u32 pa, pb;
static char heard[2][96];       /* the last thing each was told at their own screen */
static int began[2], ended[2], beaten[2];

static void run(int ticks) {
    for (int t = 0; t < ticks; t++) {
        online_step(&O);
        for (int c = 0; c < 2; c++) {
            const sim *const w = O.world[c ? B : A];
            for (int i = 0; w && i < w->event_count; i++) {
                const sim_event *const e = &w->events[i];
                if (e->kind == EV_MESSAGE) snprintf(heard[c], sizeof heard[c], "%s", e->text);
                began[c] += e->kind == EV_RAID_START;
                if (e->kind == EV_RAID_END) { ended[c]++; beaten[c] = e->value > 0; }
            }
        }
    }
}
static u32 put(u32 who, const char *id, vec3 at) {
    sim_cmd c = { .kind = CMD_BUILD, .who = (u8)who, .trusted = 1, .a = (u32)piece_of(id), .pos = at, .slots = NO_SLOTS };
    static sim_input in[MAX_PLAYERS];
    u32 index = NONE32;
    player *const p = &S->players[who];
    const vec3 stood = p->body.pos;
    memset(p->known, 1, (size_t)C.research_count);
    p->cheats.build_free = 1; p->body.pos = v3_add(at, v3(2.4f, 0.05f, 2.4f));
    sim_tick(S, in, MAX_PLAYERS, &c, 1);
    p->cheats.build_free = 0; p->body.pos = stood;
    if (!saw(S, EV_PIECE_PLACED, who, &index)) printf("  %s not put: %s\n", id, told(S, who));
    return index;
}
static u64 raid_messages(void) { server_stats st; server_get_stats(O.sv, &st); return st.own_parts[10]; }
static int raiders(u32 base_, int kill) {
    int n = 0;
    for (u32 i = 0; i < (u32)S->creature_top; i++) {
        if (!S->creatures[i].used || S->creatures[i].mode == CM_DEAD || !S->creatures[i].raid || S->creatures[i].base != base_) continue;
        n++;
        if (kill) creature_damage(S, i, 1e6f, DMG_BLUNT, S->creatures[i].body.pos, NOBODY);
    }
    return n;
}
/* What a copy shows its player of the raid on that base: the state, 0 when its HUD would say nothing */
static int shown(int c, u32 base_) {
    const sim *const w = O.world[c];
    const base_state *const b = raid_at(w, w->players[c == A ? pa : pb].body.pos);
    return b && b == &w->bases[base_] ? b->raid : 0;
}

static u32 bi;
static const vec3 home = { 700, 20, 690 };
static void begin(float strength) {
    const net_link wire = { .delay_ms = 40, .jitter_ms = 10, .loss = 0.02f };
    sim *const world = world_flat(ON_SEED);
    online_start(&O, world, &wire, (server_config){ 0 });
    S = server_sim(O.sv);
    S->cheats.no_weather = 1;
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); exit(1); }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    S->time = 3.4 * DAY_SECONDS;
    put_player(S, pa, home.x + 1, home.z + 5); put_player(S, pb, home.x + 900, home.z);
    S->players[pa].cheats.god = S->players[pb].cheats.god = 1;
    for (int k = 0; k < 4; k++) put(pa, "foundation_wood", v3_add(home, v3(3.0f * (float)(k % 2), 0, 3.0f * (float)(k / 2))));
    const u32 wall = put(pa, "wall_wood", v3_add(home, v3(0, 0, -1.5f)));
    put(pa, "chest_wood", v3_add(home, v3(-0.6f, 0, 0.6f)));
    S->players[pa].bed_piece = put(pa, "bed_roll", v3_add(home, v3(3, 0, 0)));
    bi = wall != NONE32 ? S->pieces[wall].base : NONE32;
    memset(heard, 0, sizeof heard); began[0] = began[1] = ended[0] = ended[1] = 0;
    run(2 * SIM_HZ);
    if (bi >= MAX_BASES || S->players[pa].bed_piece == NONE32) { printf("no base\n"); exit(1); }
    CHECK(!raid_messages() && !shown(A, bi), "no raid, no word of one");
    raid_start(S, pa, strength);
    run(SIM_HZ);
}

static void test_warning(void) {
    begin(6.1f);
    const sim *const wa = O.world[A], *const wb = O.world[B];
    const base_state *const b = &S->bases[bi];
    CHECK(b->raid == RAID_WARNING && shown(A, bi) == RAID_WARNING, "a raid is on its way: %d on the server, %d on her screen", b->raid, shown(A, bi));
    CHECK(fabsf(wa->bases[bi].timer - b->timer) < 0.3f && v3_dist(wa->bases[bi].pos, b->pos) < 1, "in %.1f s she reads, %.1f s it is; %.1f m off", (double)wa->bases[bi].timer, (double)b->timer, (double)v3_dist(wa->bases[bi].pos, b->pos));
    CHECK(!wb->bases[bi].raid && !shown(B, bi) && v3_len(wb->bases[bi].pos) == 0, "Bob, 900 m off and no part of it, knows of no raid and of no place: %d, %.0f", wb->bases[bi].raid, (double)v3_len(wb->bases[bi].pos));
    /* the countdown is counted at hers: ten seconds on, nothing more was said */
    const u64 told_ = raid_messages();
    run(10 * SIM_HZ);
    CHECK(told_ == 1 && raid_messages() == 1 && fabsf(wa->bases[bi].timer - b->timer) < 0.3f && b->timer < 20, "one message for the warning: %llu, then %llu; %.1f s for %.1f s", (unsigned long long)told_, (unsigned long long)raid_messages(), (double)wa->bases[bi].timer, (double)b->timer);
    /* whoever comes near is told, and whoever leaves again is not kept in the know */
    put_player(S, pb, home.x + 60, home.z);
    run(2 * SIM_HZ);
    CHECK(shown(B, bi) == RAID_WARNING && fabsf(wb->bases[bi].timer - b->timer) < 0.3f, "Bob, 60 m from it: %d, %.1f s for %.1f s", shown(B, bi), (double)wb->bases[bi].timer, (double)b->timer);
    put_player(S, pb, home.x + 900, home.z);
    run(2 * SIM_HZ);
    CHECK(!wb->bases[bi].raid && !shown(B, bi), "and gone again: %d", wb->bases[bi].raid);
    /* her own base she hears of from anywhere, though her screen says it only near */
    put_player(S, pa, home.x - 600, home.z);
    run(2 * SIM_HZ);
    CHECK(wa->bases[bi].raid == RAID_WARNING && !shown(A, bi), "from 600 m: her copy has %d, her screen %d", wa->bases[bi].raid, shown(A, bi));
    put_player(S, pa, home.x + 1, home.z + 5);
    /* the wave */
    for (int i = 0; i < 40 * SIM_HZ && b->raid == RAID_WARNING; i++) run(1);
    run(SIM_HZ);
    CHECK(b->raid == RAID_FIRST_WAVE && shown(A, bi) == RAID_FIRST_WAVE && began[0] == 1 && !began[1] && raiders(bi, 0) > 0, "they are here: %d on the server, %d on her screen, %d horns at hers, %d at his, %d raiders", b->raid, shown(A, bi), began[0], began[1], raiders(bi, 0));
    /* one wave, beaten */
    raiders(bi, 1);
    run(2 * SIM_HZ);
    CHECK(!b->raid && !wa->bases[bi].raid && !shown(A, bi) && ended[0] == 1 && beaten[0] && !strcmp(heard[0], "The raid is beaten"), "beaten: %d at hers, %d ends heard, '%s'", wa->bases[bi].raid, ended[0], heard[0]);
    CHECK(raid_messages() <= 8, "all of it in %llu messages", (unsigned long long)raid_messages());
    printf("  a raid of one wave, with a visitor: %llu messages about it\n", (unsigned long long)raid_messages());
    online_end(&O);
}

/* Two waves, and the two ends that are no victory */
static void test_waves(int sated) {
    begin(13);
    const sim *const wa = O.world[A];
    base_state *const b = &S->bases[bi];
    for (int i = 0; i < 40 * SIM_HZ && b->raid == RAID_WARNING; i++) run(1);
    run(SIM_HZ);
    CHECK(b->raid == RAID_FIRST_WAVE && shown(A, bi) == RAID_FIRST_WAVE, "the first wave: %d, %d", b->raid, shown(A, bi));
    raiders(bi, 1);
    run(2 * SIM_HZ);
    CHECK(b->raid == RAID_FIRST_WAVE + 1 && shown(A, bi) == RAID_FIRST_WAVE + 1 && !strcmp(heard[0], "Wave 2 of 2"), "the second: %d on the server, %d on her screen, '%s'", b->raid, shown(A, bi), heard[0]);
    CHECK(fabsf(wa->bases[bi].timer - b->timer) < 0.3f, "its clock: %.1f for %.1f", (double)wa->bases[bi].timer, (double)b->timer);
    if (sated) b->taken = 1000;
    else {
        /* the server's clock is set on: that is news, and the copy follows */
        b->timer = 4;
        run(SIM_HZ);
        CHECK(fabsf(wa->bases[bi].timer - b->timer) < 0.3f, "a clock set anew: %.1f for %.1f", (double)wa->bases[bi].timer, (double)b->timer);
    }
    run(5 * SIM_HZ);
    const char *const why = sated ? "The raiders have done their damage and leave" : "The raiders give up";
    CHECK(!b->raid && !wa->bases[bi].raid && !shown(A, bi) && ended[0] == 1 && !beaten[0] && !strcmp(heard[0], why), "%s: %d at hers, %d ends heard, '%s'", why, wa->bases[bi].raid, ended[0], heard[0]);
    online_end(&O);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    for (int i = 0; i < C.creature_count; i++) C.creatures[i].density = 0;      /* nobody but the raiders */
    test_warning();
    test_waves(0);
    test_waves(1);
    if (g_fails) printf("%d failed\n", g_fails); else printf("online raid ok\n");
    return g_fails != 0;
}
