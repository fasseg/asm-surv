/* A full server: 128 players who only talk (no world of their own), spread over the map as a busy evening might look,
 * and then all in one spot. What does each of them cost on the line, and how fresh is what they are shown? */
#include "online_fixture.h"

static online O;
static sim *S;
static net_addr g_server;
static struct { u64 down, up, down_packets, up_packets; } g_line[ON_MAX];

static int who_is(const net_addr *a) {
    char text[64];
    int x, y;
    net_addr_text(a, text, sizeof text);
    return sscanf(text, "10.1.%d.%d", &x, &y) == 2 ? x * 200 + y - 1 : -1;
}
static int tap(void *ctx, const net_addr *from, const net_addr *to, u8 *data, int *len) {
    (void)ctx; (void)data;
    const int down = net_addr_same(from, &g_server), i = who_is(down ? to : from);
    if (i >= 0 && i < ON_MAX) { if (down) { g_line[i].down += (u64)*len; g_line[i].down_packets++; } else { g_line[i].up += (u64)*len; g_line[i].up_packets++; } }
    return 1;
}

typedef struct mind { float yaw; int still, until; vec3 home; float leash; } mind;
static mind g_mind[ON_MAX];
/* People: they stand about, walk a bit, turn their heads, sometimes run or jump, and stay around their place */
static void think(rng *r, int i, u32 slot, int t) {
    mind *const m = &g_mind[i];
    const vec3 pos = S->players[slot].body.pos;
    if (t >= m->until) {
        m->until = t + 30 + (int)rng_below(r, 240);
        m->still = rng_below(r, 100) < 35;
        m->yaw = rng_range(r, -PI_F, PI_F);
    }
    const vec3 back = v3_sub(m->home, pos);
    if (hypotf(back.x, back.z) > m->leash) { m->yaw = atan2f(-back.x, -back.z); m->still = 0; }
    O.in[i] = (sim_input){ .yaw = m->yaw + 0.2f * sinf((float)(t + i * 13) * 0.03f), .pitch = 0.1f * sinf((float)(t + i * 7) * 0.02f), .move_z = m->still ? 0 : -1,
                           .sprint = !m->still && (t / 200 + i) % 5 == 0, .jump = (t + i * 31) % 400 == 0, .crouch = m->still && (t / 300 + i) % 9 == 0 };
}

typedef struct result { double down_mean, down_max, up_mean, up_max, down_wire_max, up_wire_max, tick_ms, tick_ms_max, hz, known; u64 rays, rewinds; } result;
static result measure(const char *what, int seconds) {
    rng r = rng_seed(17);
    server_stats s0, s1;
    client_stats c0[ON_MAX], c1;
    result out = { 0 };
    for (int t = 0; t < 4 * SIM_HZ; t++) { for (int i = 0; i < O.count; i++) think(&r, i, client_me(O.cl[i]), t); online_step(&O); }      /* settle */
    memset(g_line, 0, sizeof g_line);
    server_get_stats(O.sv, &s0);
    for (int i = 0; i < O.count; i++) client_get_stats(O.cl[i], &c0[i]);
    double spent = 0, worst = 0;
    for (int t = 0; t < seconds * SIM_HZ; t++) {
        for (int i = 0; i < O.count; i++) think(&r, i, client_me(O.cl[i]), t + 1000);
        /* the server's share of the step, timed apart from the 128 clients that live in this process too */
        const double t0 = now_ms();
        server_tick(O.sv);
        const double took = now_ms() - t0;
        spent += took; worst = fmax(worst, took);
        for (int i = 0; i < O.count; i++) { client_update(O.cl[i]); client_tick(O.cl[i], &O.in[i], 0, 0); }
        net_sim_advance(O.net, O.ticks % 3 ? 16667 : 16666);
        O.ticks++;
    }
    server_get_stats(O.sv, &s1);
    u64 moves = 0, shown = 0;
    for (int i = 0; i < O.count; i++) {
        const double down = (double)g_line[i].down / seconds, up = (double)g_line[i].up / seconds;
        out.down_mean += down / O.count; out.up_mean += up / O.count;
        out.down_max = fmax(out.down_max, down); out.up_max = fmax(out.up_max, up);
        /* on the wire each packet has 28 bytes of IPv4 and UDP in front (48 with IPv6) */
        out.down_wire_max = fmax(out.down_wire_max, down + 28.0 * (double)g_line[i].down_packets / seconds);
        out.up_wire_max = fmax(out.up_wire_max, up + 28.0 * (double)g_line[i].up_packets / seconds);
        client_get_stats(O.cl[i], &c1);
        moves += c1.player_moves - c0[i].player_moves; shown += c1.shown_ticks - c0[i].shown_ticks;
        out.known += (double)c1.known_players / O.count;
    }
    out.hz = shown ? (double)moves * SIM_HZ / (double)shown : 0;
    out.tick_ms = spent / (seconds * SIM_HZ); out.tick_ms_max = worst;
    out.rays = (s1.rays - s0.rays) / (u64)seconds; out.rewinds = s1.rewinds - s0.rewinds;
    printf("  %s: down %.1f kB/s on average, %.1f at most (%.1f with IP and UDP headers); up %.2f on average, %.2f at most (%.2f); each knows %.1f others, a moving one is renewed %.1f times a second; "
           "server tick %.2f ms on average, %.2f at worst; %llu sight rays a second\n", what, out.down_mean / 1000, out.down_max / 1000, out.down_wire_max / 1000, out.up_mean / 1000, out.up_max / 1000, out.up_wire_max / 1000,
           out.known, out.hz, out.tick_ms, out.tick_ms_max, (unsigned long long)out.rays);
    return out;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    const int seconds = getenv("ONLINE_TIME") ? 30 : 8;
    online_start(&O, world_flat(ON_SEED), 0, (server_config){ .guard = { .watch = 1, .decoys = 1, .kick_proven = 1 } });
    S = server_sim(O.sv);
    net_addr_parse(&g_server, ON_SERVER, 0);
    net_sim_tap(O.net, tap, 0);
    for (int t = 0; t < 30 * SIM_HZ && online_playing(&O) < MAX_PLAYERS; t++) {
        if (O.count < MAX_PLAYERS) for (int k = 0; k < 4 && O.count < MAX_PLAYERS; k++) { char name[16]; snprintf(name, sizeof name, "Bot %d", O.count); online_join(&O, 0, name); }
        online_step(&O);
    }
    CHECK(online_playing(&O) == MAX_PLAYERS, "%d of %d got in", online_playing(&O), MAX_PLAYERS);
    if (g_fails) return 1;

    /* An evening: eight camps of eight, eight bands of four on the road, thirty-two on their own */
    rng r = rng_seed(4);
    for (int i = 0; i < O.count; i++) {
        const u32 slot = client_me(O.cl[i]);
        const int group = i < 64 ? i / 8 : i < 96 ? 8 + (i - 64) / 4 : 16 + (i - 96);
        rng place = rng_seed(1000 + (u64)group);
        const vec3 centre = v3(rng_range(&place, -1500, 1500), 0, rng_range(&place, -1500, 1500));
        const float spread = i < 64 ? 25 : i < 96 ? 8 : 0;
        g_mind[i] = (mind){ .home = centre, .leash = i < 64 ? 35 : 400 };
        put_player(S, slot, centre.x + rng_range(&r, -spread, spread), centre.z + rng_range(&r, -spread, spread));
    }
    const result evening = measure("spread over the map", seconds);
    CHECK(evening.down_wire_max < 25000, "%.0f bytes a second down", evening.down_wire_max);
    CHECK(evening.up_wire_max < 4000, "%.0f bytes a second up", evening.up_wire_max);
    CHECK(evening.known > 3 && evening.hz > 15, "each knows %.1f others, renewed %.1f times a second", evening.known, evening.hz);

    /* Everybody on one square */
    for (int i = 0; i < O.count; i++) {
        const float a = rng_range(&r, 0, 2 * PI_F), d = 28 * sqrtf(rng_f(&r));
        g_mind[i] = (mind){ .home = v3(0, 0, 0), .leash = 30 };
        put_player(S, client_me(O.cl[i]), d * cosf(a), d * sinf(a));
    }
    const result square = measure("all in one spot", seconds);
    CHECK(square.known > MAX_PLAYERS - 1.5, "each knows %.1f others", square.known);
    CHECK(square.up_wire_max < 4000, "%.0f bytes a second up", square.up_wire_max);
    CHECK(square.down_wire_max < 25000, "%.0f bytes a second down", square.down_wire_max);
    CHECK(square.hz > 5, "a moving player is renewed %.1f times a second", square.hz);
    CHECK(online_playing(&O) == MAX_PLAYERS, "nobody fell out: %d", online_playing(&O));
    server_stats st;
    server_get_stats(O.sv, &st);
    CHECK(st.inputs_idle * 50 < st.inputs, "%llu of %llu input ticks were made up", (unsigned long long)st.inputs_idle, (unsigned long long)st.inputs);
    for (u32 i = 0; i < MAX_PLAYERS; i++) CHECK(guard_verdict(server_guard(O.sv), i) == VERDICT_CLEAR, "player %u is under suspicion for playing", i);

    /* A bad line, and everybody doing what players do: orders of every kind, animals to hunt. Nobody is noted for it.
     * (The long run, in a town, over ten minutes: build/plain/bench_sim online, with ONLINE_TIME=1.) */
    net_sim_link(O.net, &(net_link){ .delay_ms = 150, .jitter_ms = 10, .loss = 0.05f });
    static bots B;
    B.d = (driver){ .r = rng_seed(7), .kinds = ALL_KINDS & ~KIND(CMD_SLEEP), .every = 60 };
    static const char *const game[] = { "wolf", "boar", "deer", "bear" };
    for (int i = 0; i < O.count; i++) {
        const u32 slot = client_me(O.cl[i]);
        const int group = i / 8;
        put_player(S, slot, (float)(group % 4) * 60 - 90 + (float)(i % 8) * 2, (float)(group / 4) * 60 - 90);
        kit(S, slot, 3);
        if (i % 8 == 0) for (int k = 0; k < 4; k++) creature_spawn(S, creature_of(game[k]), ground_at(S, S->players[slot].body.pos.x + 6 + (float)k * 3, S->players[slot].body.pos.z + 14), 0);
    }
    server_stats before;
    server_get_stats(O.sv, &before);
    const int bad_seconds = getenv("ONLINE_TIME") ? 120 : 20;
    for (int t = 0; t < bad_seconds * SIM_HZ; t++) { bots_step(&O, &B, S, t); online_step(&O); }
    server_get_stats(O.sv, &st);
    const int worst = bots_verdict(O.sv, 1);
    printf("  %d s at 150 ms each way and 5%% loss: %llu orders sent, %llu carried out, %llu refused; %llu blows and shots by the hunters, %llu looked back for\n", bad_seconds, (unsigned long long)B.orders,
           (unsigned long long)(st.commands - before.commands), (unsigned long long)(st.commands_refused - before.commands_refused), (unsigned long long)B.strikes, (unsigned long long)(st.rewinds - before.rewinds));
    CHECK(worst == VERDICT_CLEAR && st.cases == 0, "playing by the rules on a bad line: verdict %d, %llu cases", worst, (unsigned long long)st.cases);
    CHECK(online_playing(&O) == MAX_PLAYERS, "nobody was thrown out: %d", online_playing(&O));
    CHECK(B.orders > (u64)bad_seconds * 60 && st.commands - before.commands > B.orders * 9 / 10 && B.strikes > 50 && st.rewinds > before.rewinds, "they did play");
    online_end(&O);
    if (g_fails) printf("%d failed\n", g_fails); else printf("online crowd ok\n");
    return g_fails != 0;
}
