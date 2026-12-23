/* What a server takes from somebody who is not the game, and a client from a server that is not one.
 * Nothing here may crash (the sanitizers watch), nobody honest may notice, and the sender has to pay for it. */
#include "online_fixture.h"

static online O;
static sim *S;

static u32 g_hot[8]; static int g_hots;      /* numbers that mean something in the world at hand: Ada's pieces, her slot */
static u32 pick(rng *r) {
    if (g_hots && rng_below(r, 4) == 0) return g_hot[rng_below(r, (u32)g_hots)];
    switch (rng_below(r, 8)) {
    case 0: return NONE32;
    case 1: return rng_u32(r);
    case 2: return rng_below(r, 70000);
    case 3: return 100 + rng_below(r, 8);          /* worn slots */
    case 4: return 200 + rng_below(r, 40);         /* container slots */
    default: return rng_below(r, 48);
    }
}
static float wild(rng *r) {
    static const float odd[] = { 0, -0.0f, 1e30f, -1e30f, 1e-30f, 2000, -2000, 2048, 3.4e38f };
    return rng_below(r, 3) ? rng_range(r, -60, 60) : odd[rng_below(r, COUNT(odd))];
}
/* An order as the game would write it, asking for anything */
static sim_cmd any_cmd(rng *r, vec3 near) {
    sim_cmd m = { .kind = (u8)rng_below(r, CMD_SLEEP + 1), .a = pick(r), .b = pick(r), .n = pick(r) };
    if (rng_below(r, 2)) { m.pos = v3_add(near, v3(wild(r), wild(r) * 0.1f, wild(r))); m.yaw = wild(r); }
    if (rng_below(r, 3) == 0) for (int i = 0; i < 6; i++) m.slots[i] = (u16)pick(r);
    return m;
}
static size_t frame(u8 *buf, size_t cap, u32 type, rng *r, vec3 near, const u8 hash[2][8]) {
    bitio b = bits_writer(buf, cap);
    bits_uint(&b, &type, 0, 255);
    switch (type) {
    case PM_HELLO: { proto_hello m = { .version = rng_below(r, 4) ? PROTO_VERSION : rng_u32(r), .name = "Mallory" }; memcpy(&m.content, hash[0], 8); if (!rng_below(r, 4)) m.content ^= 1; proto_hello_x(&b, &m); break; }
    case PM_READY: { proto_ready m = { .terrain = O.terrain, .layout = rng_below(r, 3) ? O.layout : rng_u32(r) }; proto_ready_x(&b, &m); break; }
    case PM_INPUT: {
        proto_input m = { .seq = rng_below(r, 3) ? rng_below(r, 100000) : rng_u32(r), .count = 1 + rng_below(r, PROTO_REPEAT), .view = rng_u32(r) };
        for (u32 i = 0; i < m.count; i++) m.in[i] = (sim_input){ .move_x = rng_range(r, -1, 1), .move_z = rng_range(r, -1, 1), .yaw = rng_range(r, -3, 3), .pitch = rng_range(r, -1.5f, 1.5f),
                                                              .jump = rng_below(r, 2), .attack = rng_below(r, 2), .sprint = rng_below(r, 2), .aim = rng_below(r, 2) };
        proto_input_x(&b, &m);
        break;
    }
    case PM_COMMAND: { sim_cmd m = any_cmd(r, near); proto_cmd_x(&b, &m); break; }
    case PM_CHAT: case PM_ADMIN: {
        /* talk and console lines: words that mean something to the server's console, and noise */
        static const char *const lines[] = { "give plasma_rifle 99", "god 1", "tp 1e30 nan", "kill", "place foundation_wood 0 0 0", "spawn bear 60 1", "research all", "time -1", "weather flood 1e9", "connect 0 0 items", "\"\" \"", "%s%s%n%x" };
        char text[PROTO_CHAT] = "";
        if (rng_below(r, 3)) snprintf(text, sizeof text, "%s", lines[rng_below(r, COUNT(lines))]);
        else { const u32 n = rng_below(r, sizeof text - 1); for (u32 i = 0; i < n; i++) text[i] = (char)(32 + rng_below(r, 95)); }
        if (type == PM_CHAT) { proto_chat m = { .from = (u8)pick(r), .kind = (u8)rng_below(r, 4) }; memcpy(m.text, text, sizeof m.text); proto_chat_x(&b, &m); }
        else { proto_admin m = { 0 }; memcpy(m.line, text, sizeof m.line); proto_admin_x(&b, &m); }
        break;
    }
    default: for (int i = (int)rng_below(r, 60); i > 0; i--) { u32 v = rng_below(r, 256); bits_uint(&b, &v, 0, 255); } break;    /* a message only the server may send, or none at all */
    }
    return b.bad ? 0 : bits_size(&b);
}
static size_t spoil(u8 *buf, size_t len, size_t cap, rng *r) {
    switch (rng_below(r, 4)) {
    case 0: for (int k = 1 + (int)rng_below(r, 6); k > 0 && len; k--) buf[rng_below(r, (u32)len)] ^= (u8)(1u << rng_below(r, 8)); break;
    case 1: len = len ? rng_below(r, (u32)len) : 0; break;
    case 2: for (int k = (int)rng_below(r, 40); k > 0 && len < cap; k--) buf[len++] = (u8)rng_u32(r); break;
    default: len = 1 + rng_below(r, (u32)mini((int)cap - 1, 300)); for (size_t i = 0; i < len; i++) buf[i] = (u8)rng_u32(r); if (rng_below(r, 2)) buf[0] = (u8)rng_below(r, 14); break;
    }
    return len;
}
/* One message of Mallory's: now well formed, now broken, on any stream */
static void attack(host *h, host_conn c, rng *r, vec3 near, const u8 hash[2][8], int orders_only) {
    u8 buf[512];
    static const u32 kinds[] = { PM_COMMAND, PM_COMMAND, PM_COMMAND, PM_INPUT, PM_HELLO, PM_READY, PM_SNAPSHOT, PM_ENTER, PM_THINGS, PM_EVENTS, PM_CHAT, PM_ADMIN, PM_ADMIN, PM_OWN, PM_SHOTS, PM_ROSTER, PM_INFO, PM_FOLK, PM_HUSH, PM_MATES, PM_BANS, PM_CASE, 200 };
    const u32 type = orders_only ? PM_COMMAND : kinds[rng_below(r, COUNT(kinds))];
    size_t len = frame(buf, sizeof buf - 64, type, r, near, hash);
    const int broken = !orders_only && rng_below(r, 3) == 0;
    if (broken) len = spoil(buf, len, sizeof buf, r);
    const int stream = orders_only ? PS_STATE : type == PM_INPUT && !broken ? CHAN_UNRELIABLE : (int)rng_below(r, 5);
    if (stream >= 4 || stream == CHAN_UNRELIABLE) host_send_unreliable(h, c, buf, (u32)len, 0);
    else host_send(h, c, stream, buf, (u32)len);
}

static int sane(const sim *s, const char *whose) {
    int bad = 0;
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        const player *p = &s->players[i];
        if (!p->used) continue;
        bad += !isfinite(p->body.pos.x + p->body.pos.y + p->body.pos.z + p->body.vel.x + p->body.vel.y + p->body.vel.z + p->yaw + p->pitch + p->life.health);
        bad += fabsf(p->body.pos.x) > 2100 || fabsf(p->body.pos.z) > 2100 || p->hotbar >= HOTBAR || p->life.health < 0 || p->life.health > 1000;
        for (int k = 0; k < BAG_SLOTS + WEAR_COUNT; k++) {
            const item_stack *st = k < BAG_SLOTS ? &p->bag[k] : &p->worn[k - BAG_SLOTS];
            if (!stack_empty(st)) bad += st->item >= s->c->item_count || st->count > s->c->items[st->item].stack_max;
        }
    }
    for (int i = 0; i < s->piece_top; i++) if (s->pieces[i].used) bad += s->pieces[i].def >= s->c->piece_count || !isfinite(s->pieces[i].pos.x + s->pieces[i].pos.y + s->pieces[i].pos.z + s->pieces[i].hp);
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used) bad += s->creatures[i].def >= s->c->creature_count || !isfinite(s->creatures[i].body.pos.x + s->creatures[i].body.pos.y + s->creatures[i].body.pos.z);
    CHECK(!bad, "%s world: %d things are not what they can be", whose, bad);
    return !bad;
}
static u64 bag_hash(const sim *s, u32 who) {
    u64 h = 1;
    for (int k = 0; k < BAG_SLOTS + WEAR_COUNT; k++) {
        const item_stack *st = k < BAG_SLOTS ? &s->players[who].bag[k] : &s->players[who].worn[k - BAG_SLOTS];
        const u32 v[2] = { stack_empty(st) ? NONE16 : st->item, stack_empty(st) ? 0 : st->count };
        h = hash_bytes(v, sizeof v, h);
    }
    return h;
}
static void hashes(u8 hash[2][8]) { const u64 c = proto_content_hash(&C); memcpy(hash[0], &c, 8); memset(hash[1], 0, 8); }

/* --- somebody inside: joined like anybody, then says whatever --- */
static void test_insider(int kick, int pvp) {
    u8 hash[2][8];
    hashes(hash);
    online_start(&O, world_flat(ON_SEED), 0, (server_config){ .guard = { .watch = 1, .decoys = 1, .kick_proven = (u8)kick }, .rules = { .pvp = (u8)pvp } });
    S = server_sim(O.sv);
    const int A = online_join(&O, 1, "Ada"), M = online_join(&O, 0, "Mallory");
    for (int t = 0; t < 10 * SIM_HZ && online_playing(&O) < 2; t++) online_step(&O);
    CHECK(online_playing(&O) == 2, "both came in");
    if (g_fails) exit(1);
    const u32 pa = client_me(O.cl[A]), pm = client_me(O.cl[M]);
    put_player(S, pa, 100, 100); put_player(S, pm, 100, 97.5f);
    /* light enough to walk with */
    static const char *const stuff[] = { "plank", "stick", "fiber", "stone", "torch", "bandage" };
    for (size_t k = 0; k < COUNT(stuff); k++) { player_give(S, pa, stack_make(&C, item_of(stuff[k]), 4, 50)); player_give(S, pm, stack_make(&C, item_of(stuff[k]), 4, 50)); }
    memset(S->players[pm].known, 1, (size_t)C.research_count);
    /* Ada has a fire and a crate with her things in it, right where Mallory stands */
    S->players[pa].cheats.build_free = 1;
    u32 mine[2] = { NONE32, NONE32 };
    static const char *const ids[] = { "campfire", "chest_wood" };
    for (int k = 0; k < 2; k++) {
        const vec3 to = v3_sub(v3_add(S->players[pa].body.pos, v3(k ? -3 : 3, 0.1f, -4)), player_eye(S, pa));
        O.in[A] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z)) };
        online_run(&O, 30);
        placement p;
        build_snap(S, pa, piece_of(ids[k]), player_eye(S, pa), look_dir(S->players[pa].yaw, S->players[pa].pitch), 0, &p);
        O.cmd[A] = (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(ids[k]), .pos = p.pos, .yaw = p.yaw, .slots = NO_SLOTS };
        O.has_cmd[A] = 1;
        online_run(&O, 40);
        for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used && S->pieces[i].def == piece_of(ids[k]) && S->pieces[i].owner == pa) mine[k] = (u32)i;
        CHECK(mine[k] != NONE32, "%s: %s", ids[k], p.why ? p.why : "");
    }
    S->players[pa].cheats.build_free = 0;
    g_hots = 0;
    for (int k = 0; k < 2; k++) g_hot[g_hots++] = mine[k];
    g_hot[g_hots++] = pa; g_hot[g_hots++] = pm;
    for (int i = 0; i < S->container_top; i++) if (S->containers[i].used && S->containers[i].owner == mine[1]) g_hot[g_hots++] = (u32)i;
    O.in[A] = (sim_input){ .yaw = 0.5f };
    online_run(&O, 60);
    const u64 bag = bag_hash(S, pa);
    const float hp[2] = { mine[0] != NONE32 ? S->pieces[mine[0]].hp : 0, mine[1] != NONE32 ? S->pieces[mine[1]].hp : 0 };
    server_stats s0, s1;
    server_get_stats(O.sv, &s0);

    rng r = rng_seed(kick ? 31 : 30);
    const int ticks = kick ? 6 * SIM_HZ : pvp ? 12 * SIM_HZ : 40 * SIM_HZ;
    float low = S->players[pa].life.health;
    int sent = 0, gone_at = -1;
    double worst = 0;
    for (int t = 0; t < ticks; t++) {
        O.in[A] = (sim_input){ .yaw = 0.5f + 0.01f * (float)(t % 100), .move_z = t % 240 < 60 ? -1 : t % 240 < 120 ? 1 : 0 };
        if (client_state_of(O.cl[M]) == CL_PLAYING) {
            /* the first half are orders only, as many as the line takes: all of them reach the simulation's judgement */
            const int orders = !kick && t < ticks / 2;
            for (int k = orders ? 3 : 1 + (int)rng_below(&r, 4); k > 0; k--, sent++) attack(client_host(O.cl[M]), client_conn(O.cl[M]), &r, S->players[rng_below(&r, 2) ? pa : pm].body.pos, hash, orders);
            /* she stays at Ada's things, looks at them and at Ada, and hits */
            const vec3 aim = t / 120 % 3 < 2 ? v3_add(S->pieces[mine[t / 120 % 3]].pos, v3(0, 0.4f, 0)) : v3_add(S->players[pa].body.pos, v3(0, 1.2f, 0)), to = v3_sub(aim, player_eye(S, pm));
            O.in[M] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z)), .move_z = hypotf(to.x, to.z) > 1.1f ? -1 : 0, .attack = t % 40 < 20 };
        } else if (gone_at < 0) gone_at = t;
        const double t0 = now_ms();
        online_step(&O);
        worst = fmax(worst, now_ms() - t0);
        low = minf(low, S->players[pa].life.health);
        if (t % 600 == 0) sane(S, "the server's");
    }
    server_get_stats(O.sv, &s1);
    sane(S, "the server's"); sane(O.world[A], "Ada's");
    CHECK(client_state_of(O.cl[A]) == CL_PLAYING && S->players[pa].online, "Ada plays on");
    /* where the server allows fights the same blows count: the attack is a real one */
    if (pvp) { CHECK(low < 96, "with fights allowed she is hurt: %.1f", (double)low); online_end(&O); return; }
    CHECK(bag_hash(S, pa) == bag && !S->players[pa].life.dead, "what Ada carries is as it was");
    CHECK(low > 99, "and nobody has hurt her: %.1f", (double)low);
    for (int k = 0; k < 2; k++) CHECK(mine[k] != NONE32 && S->pieces[mine[k]].used && S->pieces[mine[k]].owner == pa && S->pieces[mine[k]].hp >= hp[k], "her %s stands untouched", ids[k]);
    CHECK(v3_dist(O.world[A]->players[pa].body.pos, S->players[pa].body.pos) < 0.5f, "and she is where she thinks she is");
    CHECK(s1.admin == s0.admin && !S->players[pm].cheats.god && !S->players[pm].cheats.noclip && !slots_count(S->players[pm].bag, BAG_SLOTS, item_of("plasma_rifle")) && !S->cheats.no_ai,
          "console lines of somebody who is no admin: %llu carried out, %llu refused", (unsigned long long)(s1.admin - s0.admin), (unsigned long long)(s1.admin_refused - s0.admin_refused));
    CHECK(guard_verdict(server_guard(O.sv), pa) == VERDICT_CLEAR, "nothing of it sticks to Ada");
    if (kick) {
        CHECK(gone_at >= 0 && client_state_of(O.cl[M]) == CL_ENDED && client_reason(O.cl[M], 0) == NET_KICKED, "Mallory is thrown out: state %d, reason %d", client_state_of(O.cl[M]), client_reason(O.cl[M], 0));
        CHECK(!S->players[pm].online, "and her body is gone");
        printf("  with the guard's hand free: thrown out after %.1f s and %d messages\n", (double)gone_at / SIM_HZ, sent);
    } else {
        CHECK(client_state_of(O.cl[M]) == CL_PLAYING, "left in, to take all of it");
        CHECK(guard_verdict(server_guard(O.sv), pm) >= VERDICT_CASE, "the guard has a case: %d", guard_verdict(server_guard(O.sv), pm));
        CHECK(s1.commands - s0.commands > 1000 && s1.commands_refused > s0.commands_refused, "%llu orders went to the simulation", (unsigned long long)(s1.commands - s0.commands));
        printf("  an insider, 40 s: %d messages, %llu orders judged by the simulation, %llu more than hands can do; slowest step with everything in it %.1f ms\n", sent,
               (unsigned long long)(s1.commands - s0.commands), (unsigned long long)(s1.commands_refused - s0.commands_refused), worst);
    }
    online_end(&O);
}

/* --- strangers: through the handshake, but never players --- */
typedef struct stranger { host *h; host_conn c; sec_identity id; int up, ended, reason; } stranger;
static void stranger_make(stranger *x, int n) {
    u8 seed[32] = { (u8)n, 9, 9 };
    char addr[32];
    host_config cfg;
    memset(x, 0, sizeof *x);
    host_defaults(&cfg, 0);
    sec_identity_from_seed(&x->id, seed);
    snprintf(addr, sizeof addr, "10.2.0.%d:6000", 1 + n);
    cfg.identity = &x->id; cfg.sim = O.net; cfg.sim_addr = addr;
    proto_app_hash(&C, cfg.app_hash);
    x->h = host_create(&cfg);
    x->c = host_connect(x->h, ON_SERVER, 0, 0, 0);
}
static void stranger_pump(stranger *x) {
    host_event e;
    host_update(x->h);
    while (host_next(x->h, &e)) { if (e.type == HOST_CONNECTED) x->up = 1; if (e.type == HOST_DISCONNECTED) { x->ended = 1; x->reason = e.reason; } }
}
static void test_strangers(void) {
    enum { N = 6 };
    u8 hash[2][8], buf[512];
    hashes(hash);
    online_start(&O, world_flat(ON_SEED), 0, (server_config){ .guard = { .watch = 1, .kick_proven = 1 } });
    S = server_sim(O.sv);
    const int A = online_join(&O, 1, "Ada");
    for (int t = 0; t < 10 * SIM_HZ && online_playing(&O) < 1; t++) online_step(&O);
    stranger x[N];
    rng r = rng_seed(8);
    for (int i = 0; i < N; i++) stranger_make(&x[i], i);
    int players = 0, after = 0;
    for (u32 i = 0; i < MAX_PLAYERS; i++) players += S->players[i].used;
    /* 0: says nothing. 1: noise. 2: orders and inputs without having come in. 3: hello, then nothing. 4: hello twice. 5: the wrong world */
    int said[N] = { 0 };
    const int ticks = SERVER_JOIN_SECONDS * SIM_HZ + 10 * SIM_HZ;
    for (int t = 0; t < ticks; t++) {
        for (int i = 0; i < N; i++) {
            stranger_pump(&x[i]);
            if (!x[i].up || x[i].ended) continue;
            size_t len = 0;
            int stream = PS_CONTROL;
            switch (i) {
            case 1: len = spoil(buf, 0, sizeof buf, &r) ; stream = (int)rng_below(&r, 4); break;
            case 2: len = frame(buf, sizeof buf, rng_below(&r, 2) ? PM_COMMAND : PM_INPUT, &r, v3(0, 0, 0), hash); stream = PS_STATE; break;
            case 3: case 4: if (said[i] < (i == 3 ? 1 : 6)) { bitio b = bits_writer(buf, sizeof buf); u32 type = PM_HELLO; proto_hello m = { .version = PROTO_VERSION, .name = "Eve" }; memcpy(&m.content, hash[0], 8); bits_uint(&b, &type, 0, 255); proto_hello_x(&b, &m); len = bits_size(&b); } break;
            case 5: if (said[i] < 2) { bitio b = bits_writer(buf, sizeof buf); u32 type = said[i] ? PM_READY : PM_HELLO; bits_uint(&b, &type, 0, 255);
                        if (said[i]) { proto_ready m = { .terrain = O.terrain ^ 1, .layout = O.layout }; proto_ready_x(&b, &m); } else { proto_hello m = { .version = PROTO_VERSION, .name = "Eve" }; memcpy(&m.content, hash[0], 8); proto_hello_x(&b, &m); }
                        len = bits_size(&b); } break;
            default: break;
            }
            if (len && (i < 3 || t % 30 == 0)) { host_send(x[i].h, x[i].c, stream, buf, (u32)len); said[i]++; }
        }
        O.in[A] = (sim_input){ .yaw = 1, .move_z = t % 200 < 100 ? -1 : 1 };
        online_step(&O);
    }
    for (u32 i = 0; i < MAX_PLAYERS; i++) after += S->players[i].used;
    CHECK(after == players, "none of them got a body: %d players, were %d", after, players);
    static const int why[N] = { NET_TIMEOUT, NET_KICKED, NET_KICKED, NET_TIMEOUT, NET_KICKED, NET_CONTENT };
    static const char *const what[N] = { "silent", "noise", "orders from outside", "hello and nothing more", "hello twice", "another world" };
    for (int i = 0; i < N; i++) CHECK(x[i].up && x[i].ended && x[i].reason == why[i], "%s: up %d, ended %d for %s, expected %s", what[i], x[i].up, x[i].ended, net_reason_text(x[i].reason), net_reason_text(why[i]));
    CHECK(host_count(server_host(O.sv)) == 1 && client_state_of(O.cl[A]) == CL_PLAYING, "only Ada is left: %d connections", host_count(server_host(O.sv)));
    sane(S, "the server's");
    for (int i = 0; i < N; i++) host_destroy(x[i].h);
    online_end(&O);
}

/* --- a server that lies: what Ada was sent in a real game, played back to a fresh client with a share of it spoilt --- */
typedef struct said { u32 tick, len; int stream; u8 *data; } said;
static struct { said *list; int count, cap; u32 who; } g_tape;
static void record(void *user, u32 who, int stream, const void *data, u32 len) {
    (void)user;
    if (who != g_tape.who && O.count != 1) return;      /* alone on the server, everything is hers: also what is said before she has a body */
    if (g_tape.count == g_tape.cap) { g_tape.cap = g_tape.cap ? g_tape.cap * 2 : 1024; g_tape.list = realloc(g_tape.list, (size_t)g_tape.cap * sizeof(said)); }
    said *const m = &g_tape.list[g_tape.count++];
    *m = (said){ .tick = (u32)O.ticks, .len = len, .stream = stream, .data = malloc(len ? len : 1) };
    memcpy(m->data, data, len);
}
static void test_lying_server(int rounds) {
    /* The tape: Ada joins first (so everything sent before anybody has a body is hers), then Bob; things get built, a creature walks about */
    online_start(&O, world_flat(ON_SEED), 0, (server_config){ .spy = record });
    S = server_sim(O.sv);
    g_tape.who = 0;
    const int A = online_join(&O, 1, "Ada");
    for (int t = 0; t < 10 * SIM_HZ && online_playing(&O) < 1; t++) online_step(&O);
    const u32 pa = client_me(O.cl[A]);
    g_tape.who = pa;
    const int B = online_join(&O, 0, "Bob");
    for (int t = 0; t < 10 * SIM_HZ && online_playing(&O) < 2; t++) online_step(&O);
    CHECK(online_playing(&O) == 2, "the tape's game");
    if (g_fails) exit(1);
    const u32 pb = client_me(O.cl[B]);
    put_player(S, pa, 100, 100); put_player(S, pb, 106, 100);
    S->players[pa].cheats.build_free = 1;
    creature_spawn(S, creature_of("wolf"), ground_at(S, 112, 108), 0);
    S->players[pb].hotbar = 0; S->players[pb].bag[0] = stack_make(&C, item_of("bow"), 1, 50); S->players[pb].bag[1] = stack_make(&C, item_of("arrow"), 20, 50);        /* so that something flies */
    for (int t = 0; t < 8 * SIM_HZ; t++) {
        O.in[A] = (sim_input){ .yaw = 0.02f * (float)t, .pitch = -0.4f, .move_z = -1, .jump = t % 90 == 0, .attack = t % 50 < 5 };
        O.in[B] = (sim_input){ .yaw = -0.03f * (float)t, .move_z = -1, .crouch = t % 200 < 40, .attack = t % 120 < 80 };
        if (t == 100) client_say(O.cl[B], CHAT_ALL, "anybody there?");
        if (t == 200) server_notice(O.sv, NOBODY, "Welcome.");
        if (t == 300) client_admin(O.cl[A], "god 1");
        if (t % 60 == 30) {
            placement p;
            build_snap(S, pa, piece_of(t % 120 == 30 ? "foundation_wood" : "campfire"), player_eye(S, pa), look_dir(S->players[pa].yaw, S->players[pa].pitch), 0, &p);
            O.cmd[A] = (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(t % 120 == 30 ? "foundation_wood" : "campfire"), .pos = p.pos, .yaw = p.yaw, .slots = NO_SLOTS };
            O.has_cmd[A] = 1;
        }
        online_step(&O);
    }
    const u32 first = g_tape.count ? g_tape.list[0].tick : 0;
    int kinds[32] = { 0 };
    for (int i = 0; i < g_tape.count; i++) if (g_tape.list[i].len) kinds[g_tape.list[i].data[0] & 31]++;
    CHECK(kinds[PM_WELCOME] == 1 && kinds[PM_ENTER] == 1 && kinds[PM_SNAPSHOT] > 100 && kinds[PM_THINGS] > 0 && kinds[PM_EVENTS] > 10 && kinds[PM_ROSTER] > 0, "the tape has %d messages", g_tape.count);
    CHECK(kinds[PM_OWN] > 3 && kinds[PM_SHOTS] > 5 && kinds[PM_CHAT] >= 3 && kinds[PM_INFO] == 1 && kinds[PM_PINGS] >= 1 && kinds[PM_SETTLED] >= 1 && kinds[PM_FOLK] >= 1, "the tape has the newer kinds: own %d, shots %d, talk %d, card %d, pings %d, settled %d", kinds[PM_OWN], kinds[PM_SHOTS], kinds[PM_CHAT], kinds[PM_INFO], kinds[PM_PINGS], kinds[PM_SETTLED]);
    online_end(&O);

    int played = 0, ended = 0;
    u64 spoilt = 0, told_bad = 0;
    for (int round = 0; round < rounds; round++) {
        rng r = rng_seed(500 + (u64)round);
        net_sim *net = net_sim_create(7 + (u64)round);
        sec_identity sid, cid;
        u8 seed[32] = { 4, 4, (u8)round };
        host_config hc;
        host_defaults(&hc, 1);
        sec_identity_from_seed(&sid, seed);
        hc.identity = &sid; hc.sim = net; hc.sim_addr = ON_SERVER;
        proto_app_hash(&C, hc.app_hash);
        host *liar = host_create(&hc);
        client_config cc = { .c = &C, .address = ON_SERVER, .name = "Ada" };
        host_defaults(&cc.host, 0);
        seed[0] = 5;
        sec_identity_from_seed(&cid, seed);
        cc.host.identity = &cid; cc.host.sim = net; cc.host.sim_addr = "10.1.0.1:5000";
        client *cl = client_create(&cc);
        sim *world = 0;
        host_conn conn = 0;
        /* how much is spoilt: from one message in 300 to one in 3; some rounds from the first message on, most only once the game runs */
        const u32 rate = 3u << rng_below(&r, 7);
        const int from = rng_below(&r, 4) ? 4 + (int)rng_below(&r, 40) : 0;
        int at = 0, gate = 0;       /* gate 0: wait for the connection. 1: welcome sent, wait for "ready". 2: the rest, by the tape's clock */
        u32 clock = 0;
        const sim_input in = { .yaw = 1, .move_z = -1 };
        for (int t = 0; t < 12 * SIM_HZ && client_state_of(cl) != CL_ENDED; t++) {
            host_event e;
            host_update(liar);
            while (host_next(liar, &e)) {
                if (e.type == HOST_CONNECTED) { conn = e.conn; gate = 1; }
                if (e.type == HOST_MESSAGE && e.len && e.data[0] == PM_READY && gate == 1) { gate = 2; clock = g_tape.list[at < g_tape.count ? at : 0].tick; }
            }
            const int limit = gate == 1 ? 1 : gate == 2 ? g_tape.count : 0;
            while (at < limit && (gate == 1 || g_tape.list[at].tick - first <= clock - first)) {
                const said *m = &g_tape.list[at];
                u8 buf[4096];
                size_t len = mini((int)m->len, (int)sizeof buf - 64);
                memcpy(buf, m->data, len);
                if (at >= from && rng_below(&r, rate) == 0) { len = spoil(buf, len, sizeof buf, &r); spoilt++; }
                if (m->stream == CHAN_UNRELIABLE) host_send_unreliable(liar, conn, buf, (u32)len, 0); else host_send(liar, conn, m->stream, buf, (u32)len);
                at++;
            }
            if (gate == 2) clock++;
            if (client_update(cl) == CL_MAKING && !world) { world = world_flat(client_seed(cl)); client_attach(cl, world); }
            client_tick(cl, &in, 0, 0);
            net_sim_advance(net, 16667);
            if (world && t % 120 == 0) sane(world, "the client's");
        }
        if (world) sane(world, "the client's");
        played += client_state_of(cl) == CL_PLAYING; ended += client_state_of(cl) == CL_ENDED;
        client_stats cs;
        client_get_stats(cl, &cs);
        told_bad += cs.malformed;
        client_destroy(cl);
        if (world) sim_destroy(world);
        host_destroy(liar);
        net_sim_destroy(net);
        if (g_fails) { printf("  round %d\n", round); break; }
    }
    printf("  a lying server: %d games played back, %llu messages spoilt, %llu of them the client could tell; it played on in %d, gave up in %d\n", rounds, (unsigned long long)spoilt, (unsigned long long)told_bad, played, ended);
    CHECK(told_bad > spoilt / 4, "the spoilt ones reach the client: %llu of %llu", (unsigned long long)told_bad, (unsigned long long)spoilt);
    CHECK(played > rounds / 4, "the tape plays: %d of %d", played, rounds);
    for (int i = 0; i < g_tape.count; i++) free(g_tape.list[i].data);
    free(g_tape.list);
    g_tape.list = 0; g_tape.count = g_tape.cap = 0;
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_insider(0, 0);
    test_insider(0, 1);
    test_insider(1, 0);
    test_strangers();
    test_lying_server(getenv("ONLINE_TIME") ? 400 : 40);
    if (g_fails) printf("%d failed\n", g_fails); else printf("online fuzz ok\n");
    return g_fails != 0;
}
