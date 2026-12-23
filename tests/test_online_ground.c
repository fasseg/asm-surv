/* Whose ground is it, through a server and two clients: Bob has a base, Ann builds beside it. Where her copy says yes the
 * server says yes, what she built is hers to wire and take apart, and a no names whose ground it is on both sides. */
#include "online_fixture.h"

static online O;
static sim *S;
static int A, B; static u32 pa, pb;

static u32 piece_at(u32 who, vec3 at) {
    for (u32 i = 0; i < (u32)S->piece_top; i++) if (S->pieces[i].used && S->pieces[i].owner == person_of(S, who) && v3_dist(S->pieces[i].pos, at) < 0.1f) return i;
    return NONE32;
}
/* What a client asks for, and a second for the answer to come back */
static void ask(int c, sim_cmd m) { for (int i = 0; i < 6; i++) m.slots[i] = NONE16; O.cmd[c] = m; O.has_cmd[c] = 1; online_run(&O, 60); }
static void to(int c, vec3 at, vec3 look) {
    const u32 who = c == A ? pa : pb;
    put_player(S, who, at.x, at.z);
    online_run(&O, 40);
    const vec3 d = v3_sub(look, player_eye(S, who));
    O.in[c] = (sim_input){ .yaw = atan2f(-d.x, -d.z), .pitch = atan2f(d.y, hypotf(d.x, d.z)) };
    online_run(&O, 20);
}
static u32 build(int c, const char *id, vec3 at) {
    const u32 who = c == A ? pa : pb, before = S->people[person_of(S, who)].pieces;
    to(c, v3_add(at, v3(0, 0, 3)), at);
    ask(c, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(id), .pos = at });
    return S->people[person_of(S, who)].pieces > before ? piece_at(who, at) : NONE32;
}
/* The console on the server's side, as Ann the admin uses it */
static int console(const char *id, vec3 at) {
    sim_cmd c = { .kind = CMD_BUILD, .who = (u8)pa, .trusted = 1, .a = (u32)piece_of(id), .pos = at, .slots = NO_SLOTS };
    static sim_input in[MAX_PLAYERS];
    sim_tick(S, in, MAX_PLAYERS, &c, 1);
    return saw(S, EV_PIECE_PLACED, pa, 0);
}
/* Every square around, and every piece: the copies give the server's answers, in the same words */
static void agree(vec3 mid, const char *when) {
    int asked = 0, no = 0;
    for (int k = 0; k < 2; k++) {
        const sim *const w = O.world[k ? B : A];
        const u32 who = k ? pb : pa;
        for (int z = -8; z <= 8; z++)
            for (int x = -8; x <= 8; x++) {
                const vec3 at = v3_add(mid, v3((float)x * 8, 0, (float)z * 8));
                char a[64], b[64];
                const char *const there = claim_named(S, who, at, claim_problem(S, who, at, 0), a, sizeof a), *const here = claim_named(w, who, at, claim_problem(w, who, at, 0), b, sizeof b);
                asked++; no += there != 0;
                CHECK(!there == !here && (!there || !strcmp(there, here)), "%s, %d %d: \"%s\" there, \"%s\" at %s's", when, x, z, there ? there : "yes", here ? here : "yes", k ? "Bob" : "Ann");
            }
        for (u32 i = 0; i < (u32)S->piece_top; i++) {
            if (!S->pieces[i].used) continue;
            CHECK(piece_whose(S, i) == S->pieces[i].owner && piece_whose(w, i) == piece_whose(S, i), "%s: piece %u is %u's there, %u's here", when, i, piece_whose(S, i), piece_whose(w, i));
            for (int r = RIGHT_USE; r <= RIGHT_LOCK; r++) CHECK(sim_may(S, who, i, (right_kind)r) == sim_may(w, who, i, (right_kind)r), "%s: right %d to piece %u", when, r, i);
        }
    }
    CHECK(no > 20 && no < asked, "%s: %d of %d places refused", when, no, asked);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    const net_link wire = { .delay_ms = 40, .jitter_ms = 10, .loss = 0.02f };
    online_start(&O, world_flat(ON_SEED), &wire, (server_config){ 0 });
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ann"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); return 1; }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    S->cheats.no_ai = S->cheats.no_weather = 1;
    S->players[pa].cheats.god = S->players[pb].cheats.god = S->players[pa].cheats.build_free = S->players[pb].cheats.build_free = 1;

    /* In the middle of a square of 16 m, six floors: a base that keeps strangers two squares away */
    const vec3 free_ = clearing(S, 300, 300, 14), at = v3_add(ground_at(S, floorf(free_.x / 16) * 16 + 5, floorf(free_.z / 16) * 16 + 8), v3(0, 0.1f, 0));
    for (int i = 0; i < S->layout->node_count; i++) {
        if (hypotf(S->layout->nodes[i].pos.x - at.x, S->layout->nodes[i].pos.z - at.z) > 90) continue;
        if (S->nodes[i].body != PHYS_NONE) phys_remove(S->phys, S->nodes[i].body);
        S->nodes[i] = (node_state){ .hp = 0, .respawn = 1e8f, .body = PHYS_NONE, .gone = 1 };
    }
    online_run(&O, 60);
    for (int k = 0; k < 6; k++) CHECK(build(B, "foundation_wood", v3_add(at, v3((float)(k % 3) * 3, 0, (float)(k / 3) * 3))) != NONE32, "Bob's floor %d: %s", k, told(S, pb));
    const vec3 in = v3_add(at, v3(16, 0, 0)), near = v3_add(at, v3(32, 0, 0)), out = v3_add(at, v3(48, 0, 0));
    agree(at, "Bob's base");

    CHECK(build(A, "purifier", in) == NONE32 && build(A, "purifier", near) == NONE32, "built on Bob's ground");
    /* From the console she builds there for him: his at once, and on every copy */
    to(A, v3_add(in, v3(0, 0, 3)), in);
    CHECK(console("purifier", in), "from the console: %s", told(S, pa));
    online_run(&O, 60);
    const u32 gift = piece_at(pb, in);
    CHECK(gift != NONE32 && sim_may(O.world[B], pb, gift, RIGHT_CHANGE) && !sim_may(O.world[A], pa, gift, RIGHT_CHANGE), "her gift is his");
    agree(at, "with a gift");
    to(B, v3_add(in, v3(0.5f, 0, 3)), v3_add(in, v3(0, 0.6f, 0)));
    ask(B, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = gift });
    CHECK(gift != NONE32 && !S->pieces[gift].used && !O.world[A]->pieces[gift].used && !O.world[B]->pieces[gift].used, "he takes it apart: %s", told(S, pb));
    const u32 pure = build(A, "purifier", out), gen = build(A, "generator", v3_add(out, v3(2.5f, 0, 0)));
    CHECK(pure != NONE32 && gen != NONE32, "just outside: %s", told(S, pa));
    if (pure == NONE32 || gen == NONE32) return 1;
    agree(at, "Ann's machines beside it");

    /* Hers on both sides, also after the seconds in which a no would be held against nobody */
    online_run(&O, 6 * SIM_HZ);
    to(A, v3_add(out, v3(1, 0, 3)), piece_center(S, pure));
    ask(A, (sim_cmd){ .kind = CMD_LINK, .a = S->pieces[gen].device, .b = S->pieces[pure].device, .n = LINK_POWER });
    CHECK(S->link_top == 1 && S->links[0].used && O.world[A]->links[0].used && O.world[B]->links[0].used, "her cable");
    ask(A, (sim_cmd){ .kind = CMD_UNLINK, .a = S->pieces[pure].device });
    CHECK(!S->links[0].used && !O.world[A]->links[0].used && !O.world[B]->links[0].used, "her cable is off again");
    CHECK(!sim_may(O.world[B], pb, pure, RIGHT_CHANGE));
    ask(A, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = pure });
    CHECK(!S->pieces[pure].used && !O.world[A]->pieces[pure].used && !O.world[B]->pieces[pure].used, "her purifier is gone everywhere: %s", told(S, pa));

    /* In his crew she builds in his base; when she leaves, it is his, and nobody is told otherwise */
    ask(B, (sim_cmd){ .kind = CMD_CREW, .a = CREW_CREATE, .text = "Neighbours" });
    ask(B, (sim_cmd){ .kind = CMD_CREW, .a = CREW_INVITE, .b = person_of(S, pa) });
    ask(A, (sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT });
    const u32 guest = build(A, "purifier", in);
    CHECK(guest != NONE32 && S->pieces[guest].owner == person_of(S, pa), "a guest's: %s", told(S, pa));
    agree(at, "as a crew");
    online_run(&O, 11 * SIM_HZ);
    ask(A, (sim_cmd){ .kind = CMD_CREW, .a = CREW_LEAVE });
    CHECK(guest == NONE32 || (S->pieces[guest].owner == person_of(S, pb) && !sim_may(O.world[A], pa, guest, RIGHT_CHANGE) && sim_may(O.world[B], pb, guest, RIGHT_CHANGE)), "what she leaves behind");
    agree(at, "after parting");
    online_end(&O);
    printf("online ground: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
