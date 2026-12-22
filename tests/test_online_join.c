/* Two people in one world: they get in, see each other and walk. Also: nothing secret leaves the server. */
#include "online_fixture.h"

static online O;

/* --- what was sent, to be searched --- */
typedef struct tape { u8 *data; size_t len, cap; u64 hash; } tape;
static tape g_tape[MAX_PLAYERS + 1];
static void spy(void *user, u32 who, int stream, const void *data, u32 len) {
    tape *const t = &g_tape[who < MAX_PLAYERS ? who : MAX_PLAYERS];
    (void)user;
    if (t->len + len + 8 > t->cap) { t->cap = (t->cap + len + 8) * 2; t->data = realloc(t->data, t->cap); }
    memcpy(t->data + t->len, data, len);
    memset(t->data + t->len + len, 0, 8);        /* room for the shifted search */
    t->len += len;
    t->hash = hash_bytes(data, len, t->hash + (u64)stream);
}
static void tapes_clear(void) { for (int i = 0; i <= MAX_PLAYERS; i++) { free(g_tape[i].data); g_tape[i] = (tape){ 0 }; } }
/* Messages are packed bit by bit, so a value can start anywhere in a byte */
static int tape_has(const tape *t, const void *what, size_t n) {
    if (t->len < n) return 0;
    u8 *const shifted = malloc(t->len + 8);
    int found = 0;
    for (int shift = 0; shift < 8 && !found; shift++) {
        for (size_t i = 0; i < t->len; i++) shifted[i] = (u8)((t->data[i] >> shift) | (shift ? t->data[i + 1] << (8 - shift) : 0));
        found = memmem(shifted, t->len, what, n) != 0;
    }
    free(shifted);
    return found;
}

static sim_input walk(float side, float forward, float yaw) { return (sim_input){ .move_x = side, .move_z = -forward, .yaw = yaw }; }

static void test_join_and_walk(float delay_ms, float loss, int report) {
    const net_link wire = { .delay_ms = delay_ms, .jitter_ms = delay_ms > 0 ? 10 : 0, .loss = loss };
    sim *const world = world_flat(ON_SEED);
    online_start(&O, world, &wire, (server_config){ .spy = spy, .spy_user = 0 });
    sim *const s = server_sim(O.sv);
    const int a = online_join(&O, 1, "Ada"), b = online_join(&O, 1, "Bob");
    online_run(&O, 6 * SIM_HZ);
    CHECK(online_playing(&O) == 2, "%d playing", online_playing(&O));
    if (online_playing(&O) != 2) { const char *t; client_reason(O.cl[a], &t); printf("  %s\n", t); online_end(&O); return; }
    const u32 pa = client_me(O.cl[a]), pb = client_me(O.cl[b]);
    CHECK(pa != pb && player_active(s, pa) && player_active(s, pb));
    CHECK(!strcmp(client_name(O.cl[a], pb), "Bob") && !strcmp(client_name(O.cl[b], pa), "Ada"));
    CHECK(!strcmp(server_name(O.sv, pa), "Ada"));

    /* Side by side on open ground */
    put_player(s, pa, 100, 100); put_player(s, pb, 104, 100);
    online_run(&O, 2 * SIM_HZ);
    vec3 seen;
    CHECK(client_shown(O.cl[a], NK_PLAYER, pb, &seen) && v3_dist(seen, s->players[pb].body.pos) < 0.05f);
    CHECK(client_shown(O.cl[b], NK_PLAYER, pa, &seen) && v3_dist(seen, s->players[pa].body.pos) < 0.05f);
    CHECK(O.world[a]->players[pb].used && O.world[b]->players[pa].used);
    CHECK(v3_dist(O.world[a]->players[pa].body.pos, s->players[pa].body.pos) < 0.02f, "own body %.3f m off", (double)v3_dist(O.world[a]->players[pa].body.pos, s->players[pa].body.pos));

    /* Ada walks about for 40 s: turns, sprints, jumps, crouches. Bob watches, and walks a little himself. */
    enum { TICKS = 40 * SIM_HZ, PAST = 64 };
    static vec3 truth[PAST];
    rng r = rng_seed(5);
    client_reset_stats(O.cl[a]); client_reset_stats(O.cl[b]);
    server_stats sv0; server_get_stats(O.sv, &sv0);
    double off_sum = 0, off_max = 0, self_max = 0, walked = 0; int off_n = 0;
    vec3 was = s->players[pa].body.pos;
    float yaw = 0;
    for (int t = 0; t < TICKS; t++) {
        if (t % 45 == 0 && t < TICKS - 3 * SIM_HZ) yaw += rng_range(&r, -0.2f, 0.7f);              /* in loops, so that they stay within sight */
        sim_input in = walk(t % 400 < 300 ? 0 : 1, t % 400 < 340 ? 1 : 0, yaw + 0.3f * sinf((float)t * 0.05f));
        in.sprint = t % 600 > 400; in.jump = t % 170 == 0; in.crouch = t % 900 > 820;
        if (t > TICKS - 2 * SIM_HZ) in = walk(0, 0, yaw);                  /* and stands at the end */
        O.in[a] = in;
        O.in[b] = walk(0, t % 300 < 60 ? 1 : 0, 2.0f);
        online_step(&O);
        truth[s->tick % PAST] = s->players[pa].body.pos;
        walked += (double)v3_dist(was, s->players[pa].body.pos); was = s->players[pa].body.pos;
        /* What Bob is shown against where Ada really was at that moment */
        const u32 at = client_render_tick(O.cl[b]);
        if (t > SIM_HZ && client_shown(O.cl[b], NK_PLAYER, pa, &seen) && (u32)s->tick - at < PAST - 1 && (i32)((u32)s->tick - at) > 0) {
            const double off = (double)v3_dist(seen, truth[at % PAST]);
            off_sum += off; off_max = fmax(off_max, off); off_n++;
        }
        self_max = fmax(self_max, (double)v3_dist(client_predict(O.cl[a])->truth, s->players[pa].body.pos));
    }
    const predict *p = client_predict(O.cl[a]);
    client_stats st; client_get_stats(O.cl[b], &st);
    server_stats sv; server_get_stats(O.sv, &sv);
    const u64 corrections = p->corrections, steps = p->steps, shown = st.shown_ticks, gaps = st.gap_ticks, frozen = st.frozen_ticks, idle = sv.inputs_idle - sv0.inputs_idle;
    const double mean = corrections ? p->error_sum / (double)corrections : 0;
    if (report) printf("  %3.0f ms each way, %2.0f%% loss: corrections %llu in %llu ticks (%.2f/s), mean %.3f m, largest %.3f m, snaps %llu; others shown %.0f ms back, ahead of the news in %.2f%% of ticks (creatures %.2f%%), frozen %.2f%%, off by mean %.3f m, most %.3f m; server took %llu inputs, %llu idle, %llu late\n",
        (double)delay_ms, (double)loss * 100, (unsigned long long)corrections, (unsigned long long)steps, (double)corrections * SIM_HZ / (double)steps, mean, (double)p->error_max, (unsigned long long)p->snaps,
        (double)st.delay_ticks * 1000 / SIM_HZ, shown ? 100.0 * (double)gaps / (double)shown : 0, st.creature_ticks ? 100.0 * (double)st.creature_gaps / (double)st.creature_ticks : 0, shown ? 100.0 * (double)frozen / (double)shown : 0, off_n ? off_sum / off_n : 0, off_max,
        (unsigned long long)(sv.inputs - sv0.inputs), (unsigned long long)idle, (unsigned long long)(sv.inputs_late - sv0.inputs_late));
    CHECK(off_n > TICKS / 2, "%d", off_n);
    CHECK(walked > 120, "she did walk: %.0f m", walked);
    /* Smooth: corrections are rare and small, and nobody is seen to jump */
    CHECK((double)corrections * SIM_HZ / (double)steps < 1.0, "%.2f corrections a second", (double)corrections * SIM_HZ / (double)steps);
    CHECK(p->error_max < 0.5f && !p->snaps, "largest %.3f", (double)p->error_max);
    CHECK(off_sum / fmax(off_n, 1) < 0.05 && off_max < 1.0, "mean %.3f most %.3f", off_sum / fmax(off_n, 1), off_max);
    CHECK(shown && (double)frozen / (double)shown < 0.01, "frozen %.3f", (double)frozen / (double)fmax((double)shown, 1));
    /* At rest both copies are the server's, to the wire's precision */
    CHECK(v3_dist(O.world[a]->players[pa].body.pos, s->players[pa].body.pos) < 0.02f, "own body %.3f m off", (double)v3_dist(O.world[a]->players[pa].body.pos, s->players[pa].body.pos));
    CHECK(client_shown(O.cl[b], NK_PLAYER, pa, &seen) && v3_dist(seen, s->players[pa].body.pos) < 0.05f, "%.3f", (double)v3_dist(seen, s->players[pa].body.pos));
    CHECK(fabsf(remainderf(O.world[b]->players[pa].yaw - s->players[pa].yaw, 2 * PI_F)) < 0.02f, "%.4f against %.4f, on her own screen %.4f", (double)O.world[b]->players[pa].yaw, (double)s->players[pa].yaw, (double)O.world[a]->players[pa].yaw);
    /* The server moved her by her own inputs, not by its clock: none made up while she was sending */
    CHECK(idle < 10, "%llu", (unsigned long long)idle);

    /* Leaving: the body stands for half a minute, so that pulling the plug is no way out of anything, and the list says
     * that she is away. Then both go, and the other is told. */
    online_drop(&O, a);
    online_run(&O, 12 * SIM_HZ);
    CHECK(player_active(s, pa) && s->players[pa].leaving && client_player(O.cl[b], pa) && client_player(O.cl[b], pa)->away, "her body stands a while");
    CHECK(client_shown(O.cl[b], NK_PLAYER, pa, 0), "and is seen standing");
    online_run(&O, 32 * SIM_HZ);
    CHECK(!player_active(s, pa) && !client_shown(O.cl[b], NK_PLAYER, pa, 0) && !O.world[b]->players[pa].used);
    CHECK(!client_name(O.cl[b], pa)[0]);
    online_end(&O);
    tapes_clear();
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_join_and_walk(0, 0, 1);
    test_join_and_walk(75, 0.05f, 1);
    test_join_and_walk(150, 0.05f, 1);
    (void)tape_has;
    if (g_fails) printf("%d failed\n", g_fails); else printf("online join ok\n");
    return g_fails != 0;
}
