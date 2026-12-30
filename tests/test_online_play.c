/* The playthrough of tests/test_play.c through the network: the same bot, the same plans, but every control it holds
 * and every command it gives leaves through a real client, crosses the simulated network, passes the guard and the
 * checks at the server's door (sim_cmd_check, not trusted), and is carried out by the server. Meanwhile the client's
 * copy of the world is compared with the server's, again and again.
 *
 * What stays as in test_play.c, and so is no proof of anything here: the bot reads the server's world, not the
 * client's copy, and its shortcuts write the server's world directly (teleporting, the stash that stands in for chests,
 * cheats.god and no_ai, the creatures put in front of it). It gives orders faster than hands could, so the guard's
 * limits turn some away; those are given again. The guard watches and judges, but throws nobody out here.
 *
 * The line has 40 ms each way and loses 2 % of the packets. By default it plays until the first part of the station
 * is in. ONLINE_TIME=1: the whole game to its ending (about 70 s without sanitizers: build/plain/test_online_play). PLAY_SEED, PLAY_LOG, PLAY_PARTS as in test_play.c. */
#define PLAY_ONLINE
#include "test_play.c"
#include "net/server.h"
#include "net/client.h"
#include "online_compare.h"

#define ADDRESS "10.0.0.1:7777"
static struct {
    net_sim *net; server *sv; client *cl; sim *copy;
    sec_identity sid, cid;
    sim_input sent; u8 any_sent;
    u64 steps, sync_steps, orders, again, checks, check_steps, worst_settle;
    int failed;
} N;

static void step(const sim_cmd *cmd) {
    client_update(N.cl);
    client_tick(N.cl, &IN, cmd, cmd != 0);
    net_sim_advance(N.net, N.steps % 3 ? 16667 : 16666);
    server_tick(N.sv);
    N.steps++;
    if (client_state_of(N.cl) != CL_PLAYING && !N.failed) {
        const char *why = "";
        client_reason(N.cl, &why);
        N.failed = 1;
        stuck("the server let go of the bot: %s", why);
    }
}

/* Until the copy is what the server's world says, at most two seconds; the world goes on meanwhile */
static void check(const char *when) {
    int n = 0, bad = online_differs(S, N.copy, client_me(N.cl), 0);
    for (; bad && n < 2 * SIM_HZ; n++) { step(0); after_tick(); bad = online_differs(S, N.copy, client_me(N.cl), 0); }
    N.checks++; N.check_steps += (u64)n;
    if ((u64)n > N.worst_settle) N.worst_settle = (u64)n;
    if (!bad) return;
    printf("the client's copy %s, at tick %llu:\n", when, (unsigned long long)S->tick);
    online_differs(S, N.copy, client_me(N.cl), 12);
    N.failed = 1;
    stuck("the client's copy differs from the server's world %s (%d differences)", when, bad);
}

static void play_start(u64 seed) {
    u8 key[32] = { 9, 8, 7 };
    server_config sc = { .c = C, .seed = seed, .quiet = 1, .secret = 0x5eed5ec2e7ull, .guard = { .watch = 1, .decoys = 1 } };
    client_config cc = { .c = C, .address = ADDRESS, .name = "Bot" };
    memset(&N, 0, sizeof N);
    N.net = net_sim_create(4242);
    net_sim_link(N.net, &(net_link){ .delay_ms = 40, .jitter_ms = 4, .loss = 0.02f });
    sec_identity_from_seed(&N.sid, key);
    key[0] = 1;
    sec_identity_from_seed(&N.cid, key);
    host_defaults(&sc.host, 1);
    sc.host.identity = &N.sid; sc.host.sim = N.net; sc.host.sim_addr = ADDRESS;
    /* the world's own character is the bot's: test_play.c plays player 0. A record without a key is handed to nobody */
    sc.world = sim_create(C, seed, MAP_REGION, 0);
    memcpy(sc.world->players[0].id, N.cid.pk, sizeof N.cid.pk);
    N.sv = server_create(&sc);
    host_defaults(&cc.host, 0);
    cc.host.identity = &N.cid; cc.host.sim = N.net; cc.host.sim_addr = "10.1.0.1:5000";
    N.cl = client_create(&cc);
    if (!N.sv || !N.cl) { printf("no server or no client\n"); exit(1); }
    S = server_sim(N.sv);
    for (int i = 0; i < 20 * SIM_HZ && !(client_state_of(N.cl) == CL_PLAYING && client_settled(N.cl)); i++) {
        if (client_update(N.cl) == CL_MAKING) { N.copy = sim_create(C, client_seed(N.cl), client_map(N.cl), client_gen(N.cl)); client_attach(N.cl, N.copy); }
        if (client_state_of(N.cl) == CL_PLAYING) client_tick(N.cl, &IN, 0, 0);
        net_sim_advance(N.net, 16667);
        server_tick(N.sv);
    }
    if (client_state_of(N.cl) != CL_PLAYING || !client_settled(N.cl) || client_me(N.cl) != 0) { printf("the bot did not get in\n"); exit(1); }
}

static int same_input(const sim_input *a, const sim_input *b) {
    return a->move_x == b->move_x && a->move_z == b->move_z && a->yaw == b->yaw && a->pitch == b->pitch && a->jump == b->jump && a->attack == b->attack
        && a->sprint == b->sprint && a->crouch == b->crouch && a->aim == b->aim;
}
static void play_tick(const sim_cmd *cmds, int n) {
    int stepped = 0;
    /* What is held has changed: the server must have carried out one tick with it before anything is asked of it */
    if (!N.any_sent || !same_input(&IN, &N.sent)) {
        N.sent = IN; N.any_sent = 1;
        step(0); stepped = 1;
        const u32 first = client_predict(N.cl)->seq;
        for (int guard_ = 0; (i32)(server_input_done(N.sv, 0) - first) < 0; guard_++) {
            if (guard_ > 5 * SIM_HZ) { N.failed = 1; stuck("the server never carried out the bot's input"); }
            after_tick(); step(0); N.sync_steps++;
        }
    }
    for (int i = 0; i < n; i++) {
        /* one at a time, each until the server has carried it out; turned away by the guard's limits: again, a little later */
        for (int tries = 0; ; tries++) {
            server_stats before, now;
            server_get_stats(N.sv, &before);
            if (stepped) after_tick();
            step(&cmds[i]); stepped = 1; N.orders++;
            server_get_stats(N.sv, &now);
            for (int wait = 0; now.commands == before.commands && now.commands_refused == before.commands_refused; wait++) {
                if (wait > 5 * SIM_HZ) { N.failed = 1; stuck("an order never arrived"); }
                after_tick(); step(0); N.sync_steps++;
                server_get_stats(N.sv, &now);
            }
            if (now.commands != before.commands) break;
            if (tries > 200) { N.failed = 1; stuck("the guard never lets this order through"); }
            N.again++;
            for (int k = 0; k < 6; k++) { after_tick(); step(0); N.sync_steps++; }
        }
    }
    if (!stepped) step(0);
    if (S->tick % (20 * SIM_HZ) == 0) check("on the way");
}

static void play_stage(int done) {
    char when[48];
    snprintf(when, sizeof when, "after part %d", done);
    check(when);
}

static void play_end(void) {
    server_stats st;
    client_stats cs;
    host_stats line = { 0 };
    server_get_stats(N.sv, &st);
    client_get_stats(N.cl, &cs);
    host_get_stats(server_host(N.sv), server_conn(N.sv, 0), &line);
    const guard *const g = server_guard(N.sv);
    const double seconds = (double)N.steps / SIM_HZ;
    printf("  through the network: %llu orders (%llu given again after the guard's limit), %llu ticks waiting for the server; inputs %llu, late %llu\n",
           (unsigned long long)N.orders, (unsigned long long)N.again, (unsigned long long)N.sync_steps, (unsigned long long)st.inputs, (unsigned long long)st.inputs_late);
    printf("  the copy was compared %llu times, equal after %.1f ticks on average, %llu at worst\n", (unsigned long long)N.checks, N.checks ? (double)N.check_steps / (double)N.checks : 0, (unsigned long long)N.worst_settle);
    printf("  down %.2f kB/s: snapshots %.2f, things %.2f, own %.2f, events %.2f; the client took %llu things, %llu own, %llu malformed\n",
           (double)(st.snapshot_bytes + st.thing_bytes + st.own_bytes + st.event_bytes) / seconds / 1000, (double)st.snapshot_bytes / seconds / 1000, (double)st.thing_bytes / seconds / 1000,
           (double)st.own_bytes / seconds / 1000, (double)st.event_bytes / seconds / 1000, (unsigned long long)cs.things, (unsigned long long)cs.own, (unsigned long long)cs.malformed);
    printf("  own, by part: bag %llu, queue %llu, research %llu, skills %llu, the rest %llu, open container %llu, open device %llu\n", (unsigned long long)st.own_parts[0], (unsigned long long)st.own_parts[1],
           (unsigned long long)st.own_parts[2], (unsigned long long)st.own_parts[3], (unsigned long long)st.own_parts[4], (unsigned long long)st.own_parts[5], (unsigned long long)st.own_parts[6]);
    printf("  the guard on a bot that is faster than hands: verdict %d\n", guard_verdict(g, 0));
    if (cs.malformed) { printf("the client could not read %llu messages\n", (unsigned long long)cs.malformed); N.failed = 1; }
    client_destroy(N.cl);
    sim_destroy(N.copy);
    server_destroy(N.sv);
    net_sim_destroy(N.net);
}

int main(void) {
    static content c;
    if (content_load(&c, "common/data")) { printf("%s\n", c.error); return 1; }
    C = &c;
    if (!getenv("ONLINE_TIME") && !getenv("PLAY_PARTS")) setenv("PLAY_PARTS", "1", 1);
    const int failed = play(getenv("PLAY_SEED") ? strtoull(getenv("PLAY_SEED"), 0, 10) : 7) || N.failed;
    printf("online play: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
