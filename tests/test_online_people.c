/* People on a server, through the network: crews and what they share, locks, the body that stays when its owner
 * leaves, kicks and bans that outlast the server, the guard's cases for admins and wardens, the limit on new keys, and
 * a world that is saved and loaded with everybody in it. Each client's copy must give the server's answers to "may I?". */
#define link unistd_link              /* sim.h has a type of that name */
#include <unistd.h>
#undef link
#include "online_fixture.h"
#include "online_compare.h"

static online O;
static sim *S;
enum { ADA, BOB, CY, WY, PEOPLE };                      /* the admin, a player, a stranger, the owner's warden */
static u32 slot[PEOPLE];
static sim *copy[PEOPLE];
static const char *const names[PEOPLE] = { "Ada", "Bob", "Cy", "Wy" };
static int heard[PEOPLE][EV_COUNT];                     /* events that reached each copy */
static char crew_text[PEOPLE][NAME_SIZE];
static u64 sent[MAX_PLAYERS + 1][PM_COUNT];             /* messages by receiver and kind, before they are sealed */

static void spy(void *user, u32 who, int stream, const void *data, u32 len) {
    (void)user; (void)stream;
    if (len && ((const u8 *)data)[0] < PM_COUNT) sent[who < MAX_PLAYERS ? who : MAX_PLAYERS][((const u8 *)data)[0]]++;
}
static void run(int ticks) {
    for (int t = 0; t < ticks; t++) {
        online_step(&O);
        for (int c = 0; c < PEOPLE && c < O.count; c++) {
            const sim *const w = O.world[c];
            for (int k = 0; w && O.cl[c] && k < w->event_count; k++) {
                heard[c][w->events[k].kind]++;
                if (w->events[k].kind == EV_CREW) memcpy(crew_text[c], w->events[k].text, NAME_SIZE);
            }
        }
    }
}
static int in(int c) {
    for (int t = 0; t < 20 * SIM_HZ && !(O.cl[c] && client_state_of(O.cl[c]) == CL_PLAYING && client_settled(O.cl[c])); t++) run(1);
    if (!O.cl[c] || client_state_of(O.cl[c]) != CL_PLAYING) return 0;
    slot[c] = client_me(O.cl[c]); copy[c] = O.world[c];
    return 1;
}
/* 0 while it plays, else why it was let go */
static int out_why(int c) {
    const char *text = "";
    return client_state_of(O.cl[c]) == CL_ENDED ? client_reason(O.cl[c], &text) : 0;
}
static void ask(int c, sim_cmd m) { for (int i = 0; i < 6; i++) m.slots[i] = NONE16; O.cmd[c] = m; O.has_cmd[c] = 1; run(40); }
static void said(int c, const char *line) { proto_chat m; while (client_chat_next(O.cl[c], &m)) {} client_admin(O.cl[c], line); run(40); }
static const char *answer(int c) { static proto_chat m; m.text[0] = 0; while (client_chat_next(O.cl[c], &m)) {} return m.text; }
static int same(int c, const char *when) {
    int bad = online_differs(S, copy[c], slot[c], 0);
    for (int t = 0; bad && t < 2 * SIM_HZ; t++) { run(1); bad = online_differs(S, copy[c], slot[c], 0); }
    if (bad) { printf("  %s's copy %s:\n", names[c], when); online_differs(S, copy[c], slot[c], 8); }
    return !bad;
}
static sec_identity key_of(int c) { sec_identity id; u8 seed[32] = { (u8)c, 0, 77 }; sec_identity_from_seed(&id, seed); return id; }

static void test_people(void) {
    char bans[600], world[600];
    snprintf(bans, sizeof bans, "build/tests/people-bans-%d.txt", (int)getpid());
    snprintf(world, sizeof world, "build/tests/people-world-%d.sav", (int)getpid());
    unlink(bans);
    const sec_identity ada_key = key_of(ADA), wy_key = key_of(WY), cy_key = key_of(CY);
    const net_link wire = { .delay_ms = 40, .jitter_ms = 4, .loss = 0.02f };
    const server_config cfg = { .admins = (const u8 (*)[SEC_KEY])ada_key.pk, .admin_count = 1, .wardens = (const u8 (*)[SEC_KEY])wy_key.pk, .warden_count = 1, .ban_file = bans,
                                .guard = { .watch = 1 }, .spy = spy };
    online_start(&O, world_flat(ON_SEED), &wire, cfg);
    S = server_sim(O.sv);
    for (int c = 0; c < PEOPLE; c++) online_join(&O, 1, names[c]);
    for (int c = 0; c < PEOPLE; c++) if (!in(c)) { printf("%s never got in\n", names[c]); exit(1); }
    const u32 pa = slot[ADA], pb = slot[BOB], pc = slot[CY], pw = slot[WY];
    put_player(S, pa, 100, 100); put_player(S, pb, 103, 100); put_player(S, pc, 130, 100); put_player(S, pw, 100, 130);
    run(60);
    const u32 her = person_of(S, pa), him = person_of(S, pb), cy = person_of(S, pc);

    /* The number a player is known by: the same for everybody who looks, nothing of the key in it, and the roles */
    const proto_roster *r = client_player(O.cl[BOB], pa);
    const u64 ada_id = r ? r->id : 0, cy_id = client_player(O.cl[ADA], pc) ? client_player(O.cl[ADA], pc)->id : 0;
    CHECK(ada_id && cy_id && ada_id != cy_id && client_player(O.cl[CY], pa)->id == ada_id && client_player(O.cl[ADA], pa)->id == ada_id && r->person == her, "everybody knows Ada by the same number");
    CHECK(memcmp(&ada_id, ada_key.pk, 8) && memcmp(&ada_id, ada_key.pk + 24, 8), "which is not a piece of her key");
    CHECK(client_info(O.cl[ADA])->role == ROLE_ADMIN && client_info(O.cl[WY])->role == ROLE_WARDEN && client_info(O.cl[BOB])->role == ROLE_PLAYER, "roles");
    for (int c = 0; c < PEOPLE; c++) CHECK(same(c, "at the start"), "%s", names[c]);

    /* Ada founds a crew and asks Bob. That he was asked is his to know and hers, not Cy's */
    ask(ADA, (sim_cmd){ .kind = CMD_CREW, .a = CREW_CREATE, .text = "Night Shift" });
    const u16 k = S->people[her].crew;
    CHECK(k && !strcmp(S->crews[k - 1].name, "Night Shift") && S->crews[k - 1].founder == her, "the crew is founded: %d", k);
    if (!k) { online_end(&O); return; }
    ask(ADA, (sim_cmd){ .kind = CMD_CREW, .a = CREW_INVITE, .b = him });
    CHECK(S->people[him].invite == k && copy[BOB]->people[him].invite == k && !copy[CY]->people[him].invite && !copy[ADA]->people[him].invite, "Bob is asked, and knows");
    CHECK(heard[BOB][EV_CREW] >= 1 && !strcmp(crew_text[BOB], "Night Shift") && !heard[CY][EV_CREW], "the news of it, with the crew's name: %d to Bob (\"%s\"), %d to Cy", heard[BOB][EV_CREW], crew_text[BOB], heard[CY][EV_CREW]);
    for (int c = 0; c < PEOPLE; c++) CHECK(same(c, "with Bob asked"), "%s", names[c]);
    ask(BOB, (sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT });
    run(60);
    CHECK(S->crews[k - 1].count == 2 && S->people[him].crew == k, "Bob is in");
    for (int c = 0; c < PEOPLE; c++) CHECK(same(c, "with the crew of two"), "%s", names[c]);
    CHECK(client_player(O.cl[CY], pa)->crew == k && client_player(O.cl[CY], pb)->crew == k && !client_player(O.cl[CY], pc)->crew && !strcmp(copy[CY]->crews[k - 1].name, "Night Shift"), "the list at Cy's has their crew and its name");

    /* What she builds is the crew's: his copy says he may, Cy's that he may not. Then she locks it for herself */
    S->players[pa].cheats.build_free = 1;
    const int before = S->piece_top;
    ask(ADA, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("foundation_wood"), .pos = v3_add(ground_at(S, 100, 97), v3(0, 0.1f, 0)) });
    u32 floor_ = NONE32;
    for (int i = 0; i < maxi(S->piece_top, before); i++) if (S->pieces[i].used && S->pieces[i].owner == her) floor_ = (u32)i;
    CHECK(floor_ != NONE32, "her piece stands");
    if (floor_ != NONE32) {
        run(60);
        CHECK(sim_may(copy[BOB], pb, floor_, RIGHT_USE) && sim_may(copy[BOB], pb, floor_, RIGHT_CHANGE) && !sim_may(copy[BOB], pb, floor_, RIGHT_LOCK), "a crew mate's rights, asked at his");
        CHECK(!sim_may(copy[CY], pc, floor_, RIGHT_USE) && !sim_may(copy[CY], pc, floor_, RIGHT_CHANGE) && sim_may(copy[ADA], pa, floor_, RIGHT_LOCK), "a stranger's, asked at Cy's");
        const vec3 near = v3_add(ground_at(S, 103, 97), v3(0, 0.1f, 0));
        CHECK(!claim_problem(S, pb, near, piece_of("foundation_wood")) == !claim_problem(copy[BOB], pb, near, piece_of("foundation_wood")) && claim_problem(S, pc, near, piece_of("foundation_wood")) && claim_problem(copy[CY], pc, near, piece_of("foundation_wood")),
              "may one build beside it? Bob: \"%s\" there, \"%s\" at his. Cy: \"%s\" there, \"%s\" at his", claim_problem(S, pb, near, 0) ? claim_problem(S, pb, near, 0) : "yes", claim_problem(copy[BOB], pb, near, 0) ? claim_problem(copy[BOB], pb, near, 0) : "yes",
              claim_problem(S, pc, near, 0) ? claim_problem(S, pc, near, 0) : "yes", claim_problem(copy[CY], pc, near, 0) ? claim_problem(copy[CY], pc, near, 0) : "yes");
        ask(ADA, (sim_cmd){ .kind = CMD_LOCK, .a = floor_, .b = LOCK_PRIVATE });
        CHECK(S->pieces[floor_].lock == LOCK_PRIVATE && copy[BOB]->pieces[floor_].lock == LOCK_PRIVATE && !sim_may(copy[BOB], pb, floor_, RIGHT_USE) && heard[BOB][EV_LOCK] >= 1, "locked for herself: he knows, and heard it");
        for (int c = 0; c < PEOPLE; c++) CHECK(same(c, "with the lock"), "%s", names[c]);
    }

    /* Crew talk and where the crew is: theirs alone. Bob far away is still on Ada's map, and on nobody else's */
    proto_chat line;
    for (int c = 0; c < PEOPLE; c++) while (client_chat_next(O.cl[c], &line)) {}
    client_say(O.cl[ADA], CHAT_CREW, "psst");
    run(40);
    CHECK(client_chat_next(O.cl[BOB], &line) && line.kind == CHAT_CREW && line.from == pa && !client_chat_next(O.cl[CY], &line) && !client_chat_next(O.cl[WY], &line), "crew talk stays in the crew");
    put_player(S, pb, 900, -700);
    run(3 * SIM_HZ);
    vec3 at = v3(0, 0, 0);
    CHECK(client_mate(O.cl[ADA], pb, &at) && v3_dist(at, S->players[pb].body.pos) < 2 && !client_shown(O.cl[ADA], NK_PLAYER, pb, 0), "Ada knows where Bob is, a kilometre off: %.0f %.0f", (double)at.x, (double)at.z);
    CHECK(client_mate(O.cl[BOB], pa, &at) && !client_mate(O.cl[CY], pb, &at) && !client_mate(O.cl[CY], pa, &at) && !client_mate(O.cl[WY], pb, &at), "and Bob where she is; the others know of neither");
    CHECK(sent[pa][PM_MATES] > 0 && sent[pb][PM_MATES] > 0 && !sent[pc][PM_MATES] && !sent[pw][PM_MATES], "nothing of it was ever sent to them: %llu, %llu", (unsigned long long)sent[pc][PM_MATES], (unsigned long long)sent[pw][PM_MATES]);
    put_player(S, pb, 103, 100);

    /* A way out when stuck: asked for, and the wait shows at home */
    ask(CY, (sim_cmd){ .kind = CMD_UNSTUCK });
    CHECK(S->players[pc].unstuck_at > S->tick && copy[CY]->players[pc].unstuck_at == S->players[pc].unstuck_at && copy[CY]->tick <= S->tick && S->tick - copy[CY]->tick < 30, "Cy waits to be put elsewhere, and his clock is the server's (%d ticks behind)", (int)(S->tick - copy[CY]->tick));

    /* Bob's line breaks. His body stands, the list says away; back within the half minute he is in it again, crew and all */
    const vec3 stood = S->players[pb].body.pos;
    online_drop(&O, BOB);
    run(3 * SIM_HZ);
    CHECK(player_active(S, pb) && S->players[pb].leaving && client_player(O.cl[ADA], pb) && client_player(O.cl[ADA], pb)->away && client_shown(O.cl[ADA], NK_PLAYER, pb, 0), "his body stands, and he is away");
    online_again(&O, BOB);
    CHECK(in(BOB) && slot[BOB] == pb && !S->players[pb].leaving && v3_dist(S->players[pb].body.pos, stood) < 1 && person_of(S, pb) == him && S->people[him].crew == k, "back in his body, in his crew");
    run(60);
    CHECK(client_player(O.cl[ADA], pb) && !client_player(O.cl[ADA], pb)->away && same(BOB, "after coming back") && same(ADA, "after Bob came back"), "and the list says so");

    /* Only admins put people out. A kick: gone at once, no body left, free to come again */
    said(BOB, "kick 3");
    CHECK(strstr(answer(BOB), "admins") && !out_why(CY), "Bob is no admin: \"%s\"", answer(BOB));
    char text[80];
    snprintf(text, sizeof text, "kick %u go away", pc);
    said(ADA, text);
    run(30);
    CHECK(out_why(CY) == NET_KICKED && !player_active(S, pc) && !client_player(O.cl[ADA], pc), "Cy is kicked (%d), and no body stays", out_why(CY));
    online_again(&O, CY);
    CHECK(in(CY) && person_of(S, slot[CY]) == cy, "he comes again, the same person");
    /* A ban goes by key, is sent to admins alone, and is written down */
    snprintf(text, sizeof text, "ban %u", slot[CY]);
    said(ADA, text);
    run(30);
    static u64 ids[8]; static char who[8][PROTO_NAME];
    CHECK(out_why(CY) == NET_BANNED && client_bans(O.cl[ADA], ids, who, 8) == 1 && ids[0] == cy_id && !strcmp(who[0], "Cy") && !client_bans(O.cl[BOB], ids, who, 8) && !client_bans(O.cl[WY], ids, who, 8), "Cy is banned (%d); Ada's list has him", out_why(CY));
    CHECK(!sent[pb][PM_BANS] && !sent[pw][PM_BANS] && sent[pa][PM_BANS], "the list went to the admin alone");
    online_again(&O, CY);
    for (int t = 0; t < 10 * SIM_HZ && !out_why(CY); t++) run(1);
    CHECK(out_why(CY) == NET_BANNED, "and stays out: %d", out_why(CY));
    {
        char hex[65], file[400] = "";
        FILE *f = fopen(bans, "r");
        if (f) { if (!fgets(file, sizeof file, f)) file[0] = 0; fclose(f); }
        sec_key_text(cy_key.pk, hex);
        CHECK(!strncmp(file, hex, 64), "his key is in the file: %.80s", file);
    }
    said(ADA, "ban 0000000000000000");
    said(ADA, text);                                     /* nobody in that place now */
    snprintf(text, sizeof text, "ban %u", pa);
    said(ADA, text);
    CHECK(strstr(answer(ADA), "you") && !out_why(ADA), "she does not ban herself: \"%s\"", answer(ADA));

    /* The guard opens a case: admins and wardens get it as the guard wrote it, numbers and fixed words, nobody's name */
    for (int n = 0; n < 40 && guard_verdict(server_guard(O.sv), pb) < VERDICT_CASE; n++) { guard_report(server_guard(O.sv), pb, EVI_IMPOSSIBLE, 1); run(2); }
    run(40);
    static char json[PROTO_CASE], none[PROTO_CASE];
    CHECK(guard_verdict(server_guard(O.sv), pb) >= VERDICT_CASE, "a case against Bob");
    CHECK(client_case_next(O.cl[WY], json) && json[0] == '{' && !strstr(json, "Bob") && !strstr(json, "Night") && client_case_next(O.cl[ADA], none) && !client_case_next(O.cl[BOB], none), "the warden has the case: %.70s", json);
    CHECK(sent[pw][PM_CASE] && sent[pa][PM_CASE] && !sent[pb][PM_CASE], "and Bob was sent none");
    said(WY, "cases");
    CHECK(strstr(answer(WY), "case") || strstr(answer(WY), "proven"), "a warden reads the list: \"%s\"", answer(WY));
    snprintf(text, sizeof text, "ban %u", pb);
    said(WY, text);
    CHECK(strstr(answer(WY), "admins") && !out_why(BOB), "but puts nobody out: \"%s\"", answer(WY));
    said(WY, "give plank 5");
    CHECK(strstr(answer(WY), "admins"), "and has no cheats: \"%s\"", answer(WY));
    said(ADA, "bans");
    CHECK(strstr(answer(ADA), "1 banned"), "\"%s\"", answer(ADA));

    /* The server stops and starts again: the world from its file, with everybody in it, and the bans from theirs */
    static sim keep;
    sim_copy_state(S, &keep);
    const u64 was = sim_hash(S);
    CHECK(sim_hash(&keep) == was && !sim_save(&keep, world), "the copy is the world, and is written");
    const u64 tick = S->tick;
    const u32 pieces = S->people[her].pieces;
    online_end(&O);
    memset(sent, 0, sizeof sent);
    sim *const again = world_flat(ON_SEED);
    char error[200] = "";
    CHECK(!sim_load(again, world, error, sizeof error) && sim_hash(again) == was, "and read again: %s", error);
    online_start(&O, again, &wire, cfg);
    S = server_sim(O.sv);
    /* Ada and the warden first. Bob is not in the world: his crew knows him all the same, a stranger has no use for him */
    O.count = PEOPLE;
    online_connect(&O, ADA, 1, names[ADA]); online_connect(&O, WY, 1, names[WY]);
    CHECK(in(ADA) && in(WY), "they are let in again");
    run(60);
    CHECK(copy[ADA]->people[him].used && !strcmp(copy[ADA]->people[him].name, "Bob") && copy[ADA]->people[him].crew == k && person_slot(copy[ADA], him) == NOBODY && same(ADA, "with Bob away"), "Ada knows her crew's Bob while he is away");
    CHECK(!copy[WY]->people[him].used && !copy[WY]->people[cy].used && copy[WY]->people[her].used && copy[WY]->crews[k - 1].count == 2, "the warden knows who is here, and the crews; not the people who are away");
    online_connect(&O, BOB, 1, names[BOB]); online_connect(&O, CY, 1, names[CY]);
    CHECK(in(BOB), "Bob too");
    for (int t = 0; t < 10 * SIM_HZ && !out_why(CY); t++) run(1);
    CHECK(out_why(CY) == NET_BANNED, "Cy is still banned: %d", out_why(CY));
    CHECK(S->tick > tick && person_of(S, slot[ADA]) == her && person_of(S, slot[BOB]) == him && S->people[her].crew == k && S->crews[k - 1].count == 2 && S->people[her].pieces == pieces && !strcmp(S->crews[k - 1].name, "Night Shift"),
          "the same people, the same crew, what she built still hers");
    CHECK(client_player(O.cl[BOB], slot[ADA]) && client_player(O.cl[BOB], slot[ADA])->id == ada_id, "and the same numbers");
    run(60);
    CHECK(same(ADA, "after the restart") && same(BOB, "after the restart"), "copies after the restart");
    /* unbanned by his number, he is in again */
    snprintf(text, sizeof text, "unban %016llx", (unsigned long long)cy_id);
    said(ADA, text);
    CHECK(!client_bans(O.cl[ADA], ids, who, 8), "unbanned: \"%s\"", answer(ADA));
    online_again(&O, CY);
    CHECK(in(CY) && person_of(S, slot[CY]) == cy, "Cy is back");
    /* nobody honest was held anything against on the way, but for what the test itself reported of Bob */
    CHECK(guard_verdict(server_guard(O.sv), slot[ADA]) == VERDICT_CLEAR && guard_verdict(server_guard(O.sv), slot[CY]) == VERDICT_CLEAR && guard_verdict(server_guard(O.sv), slot[WY]) == VERDICT_CLEAR, "the guard has nothing on the others");
    online_end(&O);
    unlink(bans); unlink(world);
    for (int i = 1; i <= 3; i++) { snprintf(text, sizeof text, "%.60s.%d", world, i); unlink(text); }
}

/* Keys are free. One address brings in only so many that were never here; who was here before always gets in */
static void test_newcomers(void) {
    online_start(&O, world_flat(ON_SEED), 0, (server_config){ .newcomers = 2 });
    S = server_sim(O.sv);
    O.one_address = 1;
    for (int c = 0; c < 3; c++) online_join(&O, 0, names[c]);
    for (int t = 0; t < 10 * SIM_HZ && !out_why(2); t++) run(1);
    const char *why = "";
    CHECK(client_state_of(O.cl[0]) == CL_PLAYING && client_state_of(O.cl[1]) == CL_PLAYING && client_reason(O.cl[2], &why) == NET_FULL && strstr(why, "address"), "the third stranger from one house is turned away: \"%s\"", why);
    server_stats st;
    server_get_stats(O.sv, &st);
    CHECK(st.newcomers_refused == 1 && S->people_top <= 3, "and takes up no record: %d", S->people_top);
    /* the first goes and comes back: no stranger */
    online_again(&O, 0);
    for (int t = 0; t < 10 * SIM_HZ && client_state_of(O.cl[0]) != CL_PLAYING && !out_why(0); t++) run(1);
    CHECK(client_state_of(O.cl[0]) == CL_PLAYING, "who was here before comes in: %d", out_why(0));
    /* from another house a stranger is welcome */
    O.one_address = 0;
    const int other = online_join(&O, 0, "Dee");
    for (int t = 0; t < 10 * SIM_HZ && client_state_of(O.cl[other]) != CL_PLAYING && !out_why(other); t++) run(1);
    CHECK(client_state_of(O.cl[other]) == CL_PLAYING, "from elsewhere: %d", out_why(other));
    online_end(&O);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (sec_init()) { printf("no cryptography\n"); return 1; }
    test_people();
    test_newcomers();
    if (g_fails) printf("%d failed\n", g_fails); else printf("online people ok\n");
    return g_fails != 0;
}
