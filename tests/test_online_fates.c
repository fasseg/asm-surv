/* How things end, told to those they concern and to nobody else: how well a creature is to whoever fights it or stands
 * near, of what somebody died to themselves (also when they come back dead) and in a line to everybody, where one's
 * remains lie to their owner alone, wherever they are, and that remains go once they are empty. */
#include "online_fixture.h"

static online O;
static sim *S;                  /* the server's world: the truth */
static int A, B; static u32 pa, pb;

static void start(float delay_ms, float loss, server_config cfg) {
    const net_link wire = { .delay_ms = delay_ms, .jitter_ms = delay_ms > 0 && loss > 0 ? 10 : 0, .loss = loss };
    online_start(&O, world_flat(ON_SEED), &wire, cfg);
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); exit(1); }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    put_player(S, pa, 200, 200); put_player(S, pb, 206, 200);
    online_run(&O, SIM_HZ);
}
static sim_input look_at(const sim *s, u32 who, vec3 at) {
    const vec3 to = v3_sub(at, player_eye(s, who));
    return (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z)) };
}
static void send(int c, sim_cmd m) { const u16 none[6] = NO_SLOTS; memcpy(m.slots, none, sizeof m.slots); O.cmd[c] = m; O.has_cmd[c] = 1; online_run(&O, 24); }
/* The server's own lines a client got since it was last asked: 1 when one of them is `expect` */
static int heard(int c, const char *expect) {
    proto_chat got = { 0 };
    int found = 0;
    while (client_chat_next(O.cl[c], &got)) found |= got.kind == CHAT_SERVER && got.from == MAX_PLAYERS && !strcmp(got.text, expect);
    return found;
}
static float bar(const sim *s, u32 i) { return s->creatures[i].used ? s->creatures[i].hp / C.creatures[s->creatures[i].def].hp : -1; }
static u64 down(int c) { client_stats n; client_get_stats(O.cl[c], &n); return n.snapshot_bytes; }

/* --- a creature's health --- */
static void test_health(void) {
    start(40, 0.03f, (server_config){ 0 });
    sim *const wa = O.world[A], *const wb = O.world[B];
    S->cheats.no_ai = 1;
    put_player(S, pb, 200, 310);                        /* Bob watches from 110 m, across open ground */
    online_run(&O, 3 * SIM_HZ);
    u64 a0 = down(A), b0 = down(B);
    online_run(&O, 10 * SIM_HZ);
    const u64 alone = down(A) - a0;
    const u32 bear = (u32)creature_spawn(S, creature_of("bear"), ground_at(S, 204, 200), 0);
    const float full = C.creatures[creature_of("bear")].hp, step = 1.0f / VITAL_FULL + 1e-4f;
    const vec3 from = S->players[pa].body.pos;
    online_run(&O, 3 * SIM_HZ);
    CHECK(bear < MAX_CREATURES && wa->creatures[bear].used && wb->creatures[bear].used, "both know of the bear");
    CHECK(bar(wa, bear) == 1 && bar(wb, bear) == 1, "whole, which nobody had to say: %.3f at hers, %.3f at his", (double)bar(wa, bear), (double)bar(wb, bear));

    /* somebody else's blow: she stands beside it and is told, he is far off and is not */
    creature_damage(S, bear, full * 0.3f, DMG_BLUNT, from, NOBODY);
    online_run(&O, 40);
    CHECK(fabsf(bar(wa, bear) - bar(S, bear)) <= step && bar(wa, bear) >= bar(S, bear), "near: %.4f for %.4f", (double)bar(wa, bear), (double)bar(S, bear));
    CHECK(bar(wb, bear) == 1, "far away and no part of it: %.3f", (double)bar(wb, bear));

    /* what it costs: twenty small wounds as she is told of them, against the same wounds as he sees them, who is told
     * everything but the health */
    online_run(&O, 2 * SIM_HZ);
    a0 = down(A); b0 = down(B);
    online_run(&O, 10 * SIM_HZ);
    const u64 quiet_a = down(A) - a0, quiet_b = down(B) - b0;
    a0 = down(A); b0 = down(B);
    for (int k = 0; k < 20; k++) { creature_damage(S, bear, full * 0.01f, DMG_BLUNT, from, NOBODY); online_run(&O, 30); }
    const i64 fight_a = (i64)(down(A) - a0 - quiet_a), fight_b = (i64)(down(B) - b0 - quiet_b);
    CHECK(fabsf(bar(wa, bear) - bar(S, bear)) <= step && bar(wb, bear) == 1, "after twenty wounds: %.4f at hers for %.4f, %.3f at his", (double)bar(wa, bear), (double)bar(S, bear), (double)bar(wb, bear));
    CHECK(quiet_a < alone + alone / 50, "a wounded creature that stands costs nothing: %llu bytes in ten seconds, %llu without it", (unsigned long long)quiet_a, (unsigned long long)alone);
    /* by itself a wound is 36 bits: the place in the packet 16, what the creature does 12, the bit that says health follows, health 7 */
    CHECK(fight_a < 20 * 6 && fight_b < 20 * 2, "twenty wounds cost her %lld bytes and him %lld", (long long)fight_a, (long long)fight_b);
    printf("  a creature's health: twenty wounds in ten seconds are %lld bytes of snapshots to who is told the health and %lld to who is not: %.1f bytes a wound to her\n",
           (long long)fight_a, (long long)fight_b, (double)fight_a / 20);

    /* his own shot from there makes it his fight */
    creature_damage(S, bear, full * 0.1f, DMG_BULLET, S->players[pb].body.pos, pb);
    online_run(&O, 1);                                  /* the tick that tells of the hit */
    online_run(&O, 40);
    CHECK(fabsf(bar(wb, bear) - bar(S, bear)) <= step && fabsf(bar(wa, bear) - bar(S, bear)) <= step, "whoever fights it: %.4f at his, %.4f at hers for %.4f", (double)bar(wb, bear), (double)bar(wa, bear), (double)bar(S, bear));
    creature_damage(S, bear, full * 2, DMG_BLUNT, from, pa);
    online_run(&O, 40);
    CHECK(S->creatures[bear].mode == CM_DEAD && bar(wa, bear) == 0 && bar(wb, bear) == 0, "dead on both: %.3f, %.3f", (double)bar(wa, bear), (double)bar(wb, bear));
    online_end(&O);
}

/* --- of what somebody died --- */
static void cause(int c, u32 who, char *out, size_t size) { const sim *const w = O.world[c]; harm_text(w, w->players[who].harm, w->players[who].harm_what, person_of(w, who), 0, out, size); }
static void test_death(void) {
    start(40, 0.03f, (server_config){ .rules = { .pvp = 1 } });
    sim *wa = O.world[A];
    player *ada = &S->players[pa], *const bob = &S->players[pb];
    char text[96];
    /* away from the camp, where the weather spares nobody */
    put_player(S, pa, 700, 700); put_player(S, pb, 706, 700);
    online_run(&O, SIM_HZ);
    heard(A, ""); heard(B, "");
    /* a wolf that finds her as good as dead */
    ada->life.health = 1;
    const u32 wolf = (u32)creature_spawn(S, creature_of("wolf"), ground_at(S, 698, 700), 0);
    for (int i = 0; i < 30 * SIM_HZ && !ada->life.dead; i++) { ada->life.health = minf(ada->life.health, 1); bob->life.health = 100; online_step(&O); }
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && wa->players[pa].life.dead && !strcmp(text, "Killed by a wolf"), "her screen says: '%s'", text);
    CHECK(heard(B, "Ada was killed by a wolf") && !heard(A, "Ada was killed by a wolf"), "the others read it, she does not need to");
    creature_damage(S, wolf, 1e6f, DMG_BLUNT, ada->body.pos, NOBODY);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    online_run(&O, 20);
    CHECK(!ada->life.dead && !ada->harm && !wa->players[pa].harm, "up again, and nothing is left of it");

    /* hunger and cold at once: the one that takes more is the one she died of */
    put_player(S, pa, 700, 700);
    online_run(&O, 30);
    ada->life.food = 0; ada->life.body_temp = 27; ada->life.health = 0.02f;
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Froze to death") && heard(B, "Ada froze to death"), "frozen while starving: '%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    ada->life.food = 0; ada->life.health = 0.005f;
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Starved") && heard(B, "Ada starved"), "starved: '%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });

    /* a fall */
    put_player(S, pa, 700, 700);
    ada->body.pos.y += 14; ada->life.health = 5;
    online_run(&O, 4 * SIM_HZ);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Fell to your death") && heard(B, "Ada fell to their death"), "fallen: '%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });

    /* Bob's fists, where people may hurt each other */
    put_player(S, pa, 707.2f, 700);
    online_run(&O, 40);
    O.in[B] = look_at(S, pb, v3_add(ada->body.pos, v3(0, 1.2f, 0)));
    O.in[B].attack = 1;
    for (int i = 0; i < 10 * SIM_HZ && !ada->life.dead; i++) { ada->life.health = minf(ada->life.health, 1); online_step(&O); }
    O.in[B].attack = 0;
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Killed by Bob") && heard(B, "Ada was killed by Bob"), "by another: '%s'", text);
    /* she pulls the plug as she lies there and comes back: the screen still knows */
    online_again(&O, A);
    for (int i = 0; i < 20 * SIM_HZ && !(O.cl[A] && client_settled(O.cl[A])); i++) online_step(&O);
    online_run(&O, 40);
    wa = O.world[A]; pa = client_me(O.cl[A]); ada = &S->players[pa];
    cause(A, pa, text, sizeof text);
    CHECK(client_settled(O.cl[A]) && wa->players[pa].life.dead && !strcmp(text, "Killed by Bob"), "back, dead, and told of what: '%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });

    /* his turret, her own grenade, the console: dealt from outside a tick, so only her screen is asked, and the words */
    put_player(S, pa, 710, 700);
    online_run(&O, 40);
    player_damage(S, pa, 1000, DMG_ENERGY, bob->body.pos, BY_PERSON | person_of(S, pb), HARM_TURRET, 0);
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Killed by Bob's turret"), "by his turret: '%s'", text);
    harm_text(S, ada->harm, ada->harm_what, person_of(S, pa), "Ada", text, sizeof text);
    CHECK(!strcmp(text, "Ada was killed by Bob's turret"), "'%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    player_damage(S, pa, 1000, DMG_EXPLOSIVE, ada->body.pos, pa, HARM_BLAST, 0);
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !strcmp(text, "Killed by your own explosive"), "by her own grenade: '%s'", text);
    harm_text(S, ada->harm, ada->harm_what, person_of(S, pa), "Ada", text, sizeof text);
    CHECK(!strcmp(text, "Ada was killed by their own explosive"), "'%s'", text);
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    online_run(&O, 40);
    cause(A, pa, text, sizeof text);
    CHECK(ada->life.dead && !text[0], "no cause is no line on her screen: '%s'", text);
    online_end(&O);
}

/* --- where one's things lie --- */
static int places(int c, vec3 *out) { return client_left(O.cl[c], out, OWN_PLACES); }
static int box_of(u32 person_, vec3 near) {
    for (int i = S->container_top - 1; i >= S->layout->loot_count; i--) {
        const container *const k = &S->containers[i];
        if (k->used && k->kind == 2 && k->owner == NONE32 && k->player == person_ && v3_dist(k->pos, near) < 3) return i;
    }
    return -1;
}
static void test_remains(void) {
    start(40, 0.03f, (server_config){ 0 });
    sim *wa = O.world[A], *const wb = O.world[B];
    player *ada = &S->players[pa];
    const int plank = item_of("plank");
    vec3 at[OWN_PLACES];
    server_stats st;
    CHECK(places(A, at) == 0 && places(B, at) == 0, "nobody has left anything yet");
    ada->bag[5] = stack_make(&C, plank, 12, 50);
    online_run(&O, 20);
    const vec3 fell = ada->body.pos;
    player_hurt(S, pa, 1000, fell, HARM_NONE);
    online_run(&O, 40);
    const int left = box_of(person_of(S, pa), fell);
    CHECK(left >= 0 && places(A, at) == 1 && v3_dist(at[0], S->containers[maxi(left, 0)].pos) < 1.5f, "she is told where her things lie: %d places, %.1f m off", places(A, at), left >= 0 ? (double)v3_dist(at[0], S->containers[left].pos) : -1);
    CHECK(places(B, at) == 0, "and he is not");
    if (left < 0) { online_end(&O); return; }
    /* a second death next to it is the same place, one far off another, and that one comes first */
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    put_player(S, pa, fell.x + 2, fell.z);
    ada->bag[0] = stack_make(&C, plank, 3, 50);
    online_run(&O, 20);
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    online_run(&O, 40);
    CHECK(places(A, at) == 1, "two bags side by side are one place: %d", places(A, at));
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });
    put_player(S, pa, 1500, -1200);
    ada->bag[0] = stack_make(&C, plank, 3, 50);
    online_run(&O, 60);
    const vec3 far_ = ada->body.pos;
    player_hurt(S, pa, 1000, far_, HARM_NONE);
    online_run(&O, 40);
    CHECK(places(A, at) == 2 && v3_dist(at[0], far_) < 3 && v3_dist(at[1], fell) < 4, "two places, the last death first: %d", places(A, at));
    send(A, (sim_cmd){ .kind = CMD_RESPAWN });

    /* she leaves and comes back far from both: her copy of the world has neither bag, the places she is told all the same */
    put_player(S, pa, -1500, 1500);
    online_run(&O, 60);
    online_again(&O, A);
    for (int i = 0; i < 20 * SIM_HZ && !(O.cl[A] && client_settled(O.cl[A])); i++) online_step(&O);
    online_run(&O, 40);
    wa = O.world[A]; pa = client_me(O.cl[A]); ada = &S->players[pa];
    CHECK(client_settled(O.cl[A]) && !wa->containers[left].used, "back, a long way from her things");
    CHECK(places(A, at) == 2 && v3_dist(at[1], fell) < 4 && places(B, at) == 0, "told again on coming in: %d places", places(A, at));
    server_get_stats(O.sv, &st);
    const u64 told = st.own_parts[9];
    online_run(&O, 10 * SIM_HZ);
    server_get_stats(O.sv, &st);
    CHECK(st.own_parts[9] == told, "and not again while nothing changes");

    /* she takes what is in the first bag: the place is gone from her list at once, the bag a moment after she shuts it */
    put_player(S, pa, fell.x - 0.8f, fell.z - 0.8f);
    put_player(S, pb, fell.x - 3, fell.z - 3);
    online_run(&O, 60);
    for (int round = 0; round < 2; round++) {
        const int k = box_of(person_of(S, pa), fell);
        if (k < 0) break;
        O.in[A] = look_at(S, pa, v3_add(S->containers[k].pos, v3(0, 0.2f, 0)));
        online_run(&O, 24);
        send(A, (sim_cmd){ .kind = CMD_INTERACT });
        CHECK(ada->open_container == (u32)k && wa->containers[k].used && wb->containers[k].used, "her bag %d, open (she looks at a %d), and there for both", k, ada->target.kind);
        for (u32 q = 0; q < CONTAINER_SLOTS; q++) if (!stack_empty(&S->containers[k].slot[q])) send(A, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 + q });
        online_run(&O, 3 * SIM_HZ);
        CHECK(S->containers[k].used && wa->containers[k].used, "empty and still open: it stays under her hands");
        send(A, (sim_cmd){ .kind = CMD_CLOSE });
        online_run(&O, 3 * SIM_HZ);
        CHECK(!S->containers[k].used && !wa->containers[k].used && wa->containers[k].body == PHYS_NONE && !wb->containers[k].used, "shut, and gone for everybody within three seconds: %d on the server, %d at hers, %d at his",
              S->containers[k].used, wa->containers[k].used, wb->containers[k].used);
        /* the scene takes a picture away only below the top: a copy that lowered it kept the topmost bag on the ground */
        CHECK(wa->container_top > k && wb->container_top > k, "the copies keep their top over the bag that went: %d and %d, bag %d", wa->container_top, wb->container_top, k);
    }
    CHECK(slots_count(ada->bag, BAG_SLOTS, plank) == 15 && places(A, at) == 1 && v3_dist(at[0], far_) < 3, "she has her 15 planks, and one place is left: %d planks, %d places", slots_count(ada->bag, BAG_SLOTS, plank), places(A, at));
    /* she dies there once more with all of it: the new bag takes a number that was an emptied one's, and is a place again */
    const int top = S->container_top;
    put_player(S, pa, fell.x - 0.8f, fell.z - 0.8f);
    online_run(&O, 30);
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    online_run(&O, 40);
    const int again = box_of(person_of(S, pa), fell);
    CHECK(again >= 0 && S->container_top == top && wa->containers[maxi(again, 0)].used && wa->containers[maxi(again, 0)].looted, "a bag in an old place of the table: %d, top %d was %d", again, S->container_top, top);
    CHECK(places(A, at) == 2 && v3_dist(at[0], fell) < 3 && places(B, at) == 0, "and she is told of it: %d places, the first %.1f m from where she fell", places(A, at), (double)v3_dist(at[0], fell));
    online_end(&O);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_health();
    test_death();
    test_remains();
    if (g_fails) printf("%d failed\n", g_fails); else printf("online fates ok\n");
    return g_fails != 0;
}
