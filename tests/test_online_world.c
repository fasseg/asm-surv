/* What a client knows of the world against what is true on the server: its copies are right, what it must not know
 * it never gets, what is hidden comes in time, corrections are smooth, and hits count where the attacker saw them. */
#include "online_fixture.h"
#include "online_compare.h"

static online O;
static sim *S;                  /* the server's world: the truth */
static int A, B; static u32 pa, pb;

/* --- everything the server sends, before it is sealed --- */
typedef struct tape { u8 *data; size_t len, cap; u64 hash, messages; } tape;
static tape g_tape[MAX_PLAYERS + 1];
static void spy(void *user, u32 who, int stream, const void *data, u32 len) {
    tape *const t = &g_tape[who < MAX_PLAYERS ? who : MAX_PLAYERS];
    (void)user;
    if (t->len + len + 16 > t->cap) { t->cap = (t->cap + len + 16) * 2; t->data = realloc(t->data, t->cap); }
    memcpy(t->data + t->len, data, len);
    memset(t->data + t->len + len, 0, 16);
    t->len += len;
    t->hash = hash_bytes(data, len, t->hash * 31 + (u64)stream + 1);
    t->messages++;
}
static void tapes_clear(void) { for (int i = 0; i <= MAX_PLAYERS; i++) { free(g_tape[i].data); g_tape[i] = (tape){ 0 }; } }
/* Messages are packed bit by bit: a value can start anywhere in a byte */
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

static void start(float delay_ms, float loss, server_config cfg) {
    const net_link wire = { .delay_ms = delay_ms, .jitter_ms = delay_ms > 0 && loss > 0 ? 10 : 0, .loss = loss };
    cfg.spy = spy;
    online_start(&O, world_flat(ON_SEED), &wire, cfg);
    S = server_sim(O.sv);
    A = online_join(&O, 1, "Ada"); B = online_join(&O, 1, "Bob");
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    if (online_playing(&O) != 2) { printf("the two never got in\n"); exit(1); }
    pa = client_me(O.cl[A]); pb = client_me(O.cl[B]);
    put_player(S, pa, 200, 200); put_player(S, pb, 206, 200);
    online_run(&O, SIM_HZ);
}
static void stop(void) { online_end(&O); tapes_clear(); }
static sim_input look_at(const sim *s, u32 who, vec3 at) {
    const vec3 to = v3_sub(at, player_eye(s, who));
    return (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z)) };
}
/* A wall of the world itself, on the server only: 2 m thick, from a to b */
static u32 wall(vec3 a, vec3 b, float height) {
    const vec3 mid = v3_mul(v3_add(a, b), 0.5f), d = v3_sub(b, a);
    static box kept[8]; static int n;                  /* the physics keeps the pointer */
    box *const bx = &kept[n++ % 8];
    *bx = (box){ v3(0, height / 2, 0), v3(v3_len(d) / 2, height / 2, 1) };
    return phys_add(S->phys, BODY_PROP, 0, mid, atan2f(-d.z, d.x), 1, bx, 1);
}
static int in_sight(u32 from, u32 of) {
    const vec3 eye = player_eye(S, from);
    for (int k = 0; k < 3; k++) if (interest_sight(S, eye, v3_add(S->players[of].body.pos, v3(0, (float)k * 0.5f - 0.6f, 0)), 1.8f)) return 1;
    return 0;
}

/* --- the copies --- */
static void test_copies(void) {
    start(40, 0, (server_config){ 0 });
    sim *const wa = O.world[A], *const wb = O.world[B];
    vec3 seen;

    /* Pieces: Ada builds through her client; both get them, with bodies to walk against */
    S->players[pa].cheats.build_free = 1;
    static const char *const ids[] = { "foundation_wood", "foundation_wood", "campfire" };
    u32 built[3] = { NONE32, NONE32, NONE32 };
    for (int k = 0; k < 3; k++) {
        const vec3 at = v3_add(S->players[pa].body.pos, k < 2 ? v3(3 + 4 * (float)k, 0.1f, -5) : v3(-5, 0.1f, 4));
        O.in[A] = look_at(S, pa, at);
        online_run(&O, 30);
        placement p;
        build_snap(S, pa, piece_of(ids[k]), player_eye(S, pa), look_dir(S->players[pa].yaw, S->players[pa].pitch), 0, &p);
        const int before = S->piece_top;
        O.cmd[A] = (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(ids[k]), .pos = p.pos, .yaw = p.yaw, .slots = NO_SLOTS };
        O.has_cmd[A] = 1;
        online_run(&O, 40);
        for (int i = 0; i < maxi(S->piece_top, before); i++) if (S->pieces[i].used && S->pieces[i].def == piece_of(ids[k]) && v3_dist(S->pieces[i].pos, p.pos) < 0.1f) built[k] = (u32)i;
        CHECK(built[k] != NONE32, "%s was not built: %s", ids[k], p.why ? p.why : "");
    }
    online_run(&O, 90);
    int pieces = 0;
    for (int w = 0; w < 2; w++) {
        const sim *const copy = w ? wb : wa;
        for (int i = 0; i < MAX_PIECES; i++) {
            const piece *t = &S->pieces[i], *c = &copy->pieces[i];
            /* what stands far off (the world's own machine, never visited) is not this client's business yet */
            if (t->used && v3_dist(t->pos, S->players[w ? pb : pa].body.pos) > INTEREST_PIECES) continue;
            CHECK(t->used == c->used, "piece %d on client %d", i, w);
            if (!t->used || !c->used) continue;
            pieces++;
            CHECK(t->def == c->def && v3_dist(t->pos, c->pos) < 1e-4f && fabsf(t->yaw - c->yaw) < 1e-5f && t->open == c->open && fabsf(t->hp - c->hp) < 0.01f, "piece %d on client %d", i, w);
            CHECK((t->body != PHYS_NONE) == (c->body != PHYS_NONE), "the body of piece %d (%s) on client %d: %u against %u", i, C.pieces[t->def].id, w, t->body, c->body);
        }
    }
    CHECK(pieces == 6, "%d pieces on two clients", pieces);
    /* One goes: gone on both */
    if (built[2] != NONE32) piece_destroy(S, built[2], NOBODY);
    online_run(&O, 90);
    CHECK(built[2] != NONE32 && !wa->pieces[built[2]].used && !wb->pieces[built[2]].used && wa->pieces[built[2]].body == PHYS_NONE);
    /* Far away nothing is told; coming back, all of it */
    put_player(S, pb, 200 + INTEREST_PIECES + 150, 200);
    online_run(&O, 60);
    if (built[1] != NONE32) piece_destroy(S, built[1], NOBODY);
    online_run(&O, 120);
    CHECK(built[1] != NONE32 && !wa->pieces[built[1]].used && wb->pieces[built[1]].used, "news of a piece 850 m away");
    put_player(S, pb, 206, 200);
    online_run(&O, 120);
    CHECK(built[1] != NONE32 && !wb->pieces[built[1]].used);

    /* Creatures */
    const int wolf = creature_spawn(S, creature_of("wolf"), ground_at(S, 215, 215), 0);
    CHECK(wolf >= 0);
    online_run(&O, 2 * SIM_HZ);
    if (wolf >= 0) {
        for (int w = 0; w < 2; w++) {
            const creature *c = &(w ? wb : wa)->creatures[wolf];
            CHECK(c->used && c->def == S->creatures[wolf].def && v3_dist(c->body.pos, S->creatures[wolf].body.pos) < 1.5f, "the wolf on client %d: %d, %.2f m off", w, c->used, (double)v3_dist(c->body.pos, S->creatures[wolf].body.pos));
        }
        creature_damage(S, (u32)wolf, 10000, DMG_BLUNT, S->players[pa].body.pos, NOBODY);
        online_run(&O, SIM_HZ);
        CHECK(!S->creatures[wolf].used || S->creatures[wolf].mode != CM_DEAD || (wa->creatures[wolf].mode == CM_DEAD && wb->creatures[wolf].mode == CM_DEAD), "a dead wolf lies on both screens");
        /* Its body is aimed at where it lies, there and here: at the hind end on the ground */
        const creature *const dead = &S->creatures[wolf];
        CHECK(dead->used && dead->mode == CM_DEAD, "the wolf is gone too soon");
        if (dead->used && dead->mode == CM_DEAD) {
            put_player(S, pa, dead->body.pos.x + 2.2f, dead->body.pos.z);
            online_run(&O, 60);
            const vec3 to = v3_sub(v3_add(dead->body.pos, yaw_rotate(v3(0, 0.1f, 0.5f), dead->yaw)), player_eye(S, pa));
            const sim_input was = O.in[A];
            O.in[A] = (sim_input){ .yaw = atan2f(-to.x, -to.z), .pitch = atan2f(to.y, hypotf(to.x, to.z)) };
            online_run(&O, 60);
            CHECK(S->players[pa].target.kind == BODY_CREATURE && S->players[pa].target.index == (u32)wolf && wa->players[pa].target.kind == BODY_CREATURE && wa->players[pa].target.index == (u32)wolf,
                  "aimed at a body: kind %d on the server, %d on the client", S->players[pa].target.kind, wa->players[pa].target.kind);
            O.in[A] = was;
        }
    }
    int extra = 0;
    for (int i = 0; i < MAX_CREATURES; i++) extra += (wa->creatures[i].used && !S->creatures[i].used) + (wb->creatures[i].used && !S->creatures[i].used);
    CHECK(!extra, "%d creatures only clients know of", extra);

    /* Clock and sky */
    CHECK(fabs(wa->time - S->time) < 0.25 && fabs(wb->time - S->time) < 0.25, "%.3f %.3f %.3f", wa->time, wb->time, S->time);
    S->weather.rain = 0.63f; S->weather.wind = 11; S->weather.cloud = 0.9f;
    online_run(&O, 2 * SIM_HZ);
    CHECK(fabsf(wa->weather.rain - S->weather.rain) < 0.01f && fabsf(wb->weather.wind - S->weather.wind) < 0.3f && wa->weather.kind == S->weather.kind, "rain %.3f against %.3f", (double)wa->weather.rain, (double)S->weather.rain);

    /* The own body's numbers come, the other's never */
    S->players[pa].life.health = 61.5f; S->players[pa].life.food = 33;
    S->players[pa].bag[0] = stack_make(&C, item_of("torch"), 1, 50); S->players[pa].hotbar = 0;
    S->players[pa].bag[9] = stack_make(&C, item_of("log"), 7, 50);            /* behind the kit every newcomer has, the client's copy too */
    S->players[pa].worn[0] = stack_make(&C, item_of("helmet_scrap"), 1, 50);
    O.in[A] = (sim_input){ .crouch = 1, .yaw = 1.0f, .pitch = -0.4f };
    online_run(&O, 2 * SIM_HZ);
    CHECK(fabsf(wa->players[pa].life.health - S->players[pa].life.health) < 0.2f && fabsf(wa->players[pa].life.food - S->players[pa].life.food) < 0.2f, "%.2f", (double)wa->players[pa].life.health);
    CHECK(wb->players[pa].life.health > 99, "Bob learns nothing of Ada's health: %.1f", (double)wb->players[pa].life.health);
    CHECK(wb->players[pa].bag[0].item == item_of("torch") && wb->players[pa].worn[0].item == item_of("helmet_scrap") && stack_empty(&wb->players[pa].bag[9]), "what she holds and wears shows");
    CHECK(wa->players[pa].bag[0].item == item_of("torch") && wa->players[pa].worn[0].item == item_of("helmet_scrap"));
    CHECK(wb->players[pa].crouching && fabsf(wb->players[pa].pitch + 0.4f) < 0.01f && fabsf(remainderf(wb->players[pa].yaw - 1.0f, 2 * PI_F)) < 0.01f);
    CHECK(client_shown(O.cl[B], NK_PLAYER, pa, &seen) && v3_dist(seen, S->players[pa].body.pos) < 0.03f);
    /* A bow being drawn shows as far as it is drawn, a crossbow as loaded or not; the sights by the flag */
    S->players[pa].bag[0] = stack_make(&C, item_of("bow"), 1, 50); S->players[pa].bag[1] = stack_make(&C, item_of("arrow"), 5, 50);
    for (int t = 0; t < 2 * SIM_HZ; t++) {
        O.in[A] = (sim_input){ .yaw = 1.0f, .attack = t > 60, .aim = 1 };
        online_step(&O);
        /* Bob is shown her 100 ms back: where the draw was then, to one step of sixteen */
        if (t > 80 && S->players[pa].draw < 0.99f) CHECK(wb->players[pa].draw > 0 && wb->players[pa].draw <= S->players[pa].draw + 0.07f && wb->players[pa].draw > S->players[pa].draw - 0.45f, "draw %.2f against %.2f at %d", (double)wb->players[pa].draw, (double)S->players[pa].draw, t);
    }
    CHECK(S->players[pa].draw > 0.5f && fabsf(wb->players[pa].draw - S->players[pa].draw) < 0.07f, "drawn %.2f, shown %.2f", (double)S->players[pa].draw, (double)wb->players[pa].draw);
    CHECK(client_acts(O.cl[B], pa) & ACT_AIM, "her sights are up");
    O.in[A] = (sim_input){ .yaw = 1.0f };
    /* The arrow flies: Bob sees it on its way, about where it is, and no longer when it is over */
    int flew = 0;
    float off = 0;
    for (int t = 0; t < 4 * SIM_HZ; t++) {
        online_step(&O);
        for (int i = 0; i < S->projectile_top; i++) {
            const projectile *const truth = &S->projectiles[i], *const shown = &wb->projectiles[i];
            if (!truth->used || !shown->used || v3_len(truth->vel) < 1) continue;
            flew++; off = maxf(off, v3_dist(truth->pos, shown->pos));
            CHECK(shown->kind == truth->kind && shown->from_player == 1 && shown->owner == pa, "what flies: kind %d, of %d", shown->kind, shown->owner);
        }
    }
    int left = 0, lies = 0;
    for (int i = 0; i < MAX_PROJECTILES; i++) { left += wb->projectiles[i].used && !S->projectiles[i].used; lies += S->projectiles[i].used; }
    /* 40 ms away and told twenty times a second: an arrow at 50 m/s is shown up to some metres behind */
    CHECK(flew >= 3 && off < 8 && !left, "the arrow was seen in flight %d ticks, %.1f m off at most; %d fly on at Bob's that are no more (%d still lie on the server)", flew, (double)off, left, lies);
    CHECK(!online_differs(S, wa, pa, 5) && !online_differs(S, wb, pb, 5), "after the shot: her arrows, his view");
    S->players[pa].bag[0] = stack_make(&C, item_of("crossbow"), 1, 50); S->players[pa].bag[0].charge = 0;
    online_run(&O, SIM_HZ);
    CHECK(wb->players[pa].draw == 0 && wb->players[pa].bag[0].item == item_of("crossbow") && !wb->players[pa].bag[0].charge, "an unloaded crossbow: draw %.2f (server %.2f), item %d, charge %d", (double)wb->players[pa].draw, (double)S->players[pa].draw, wb->players[pa].bag[0].item, wb->players[pa].bag[0].charge);
    S->players[pa].bag[0].charge = 1;
    online_run(&O, SIM_HZ);
    CHECK(wb->players[pa].bag[0].charge == 1 && !(client_acts(O.cl[B], pa) & ACT_AIM), "a loaded one: charge %d (server %d), acts %x", wb->players[pa].bag[0].charge, S->players[pa].bag[0].charge, client_acts(O.cl[B], pa));
    S->players[pa].bag[0] = stack_make(&C, item_of("torch"), 1, 50); S->players[pa].bag[1] = (item_stack){ 0 };
    O.in[A] = (sim_input){ .yaw = 1.0f };

    /* What happens is heard once: her own jump by her own count, his from the server */
    int own = 0, hers_at_bob = 0, steps = 0;
    for (int t = 0; t < 3 * SIM_HZ; t++) {
        O.in[A] = (sim_input){ .yaw = 1.0f, .move_z = t > 60 ? -1 : 0, .jump = t == 20 };
        online_step(&O);
        for (int i = 0; i < wa->event_count; i++) own += wa->events[i].kind == EV_JUMP && wa->events[i].who == pa;
        for (int i = 0; i < wb->event_count; i++) { hers_at_bob += wb->events[i].kind == EV_JUMP && wb->events[i].who == pa; steps += wb->events[i].kind == EV_FOOTSTEP && wb->events[i].who == pa; }
    }
    CHECK(own == 1 && hers_at_bob == 1 && steps > 2, "her jump %d times at hers, %d at his; %d of her steps at his", own, hers_at_bob, steps);
    stop();
}

/* --- what is one's own, and what is in things --- */
static void send(int c, sim_cmd m) { O.cmd[c] = m; O.has_cmd[c] = 1; online_run(&O, 24); }
static u32 built_by(int c, u32 who, const char *id, vec3 at) {
    O.in[c] = look_at(S, who, at);
    online_run(&O, 24);
    placement p;
    build_snap(S, who, piece_of(id), player_eye(S, who), look_dir(S->players[who].yaw, S->players[who].pitch), 0, &p);
    const int before = S->piece_top;
    send(c, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(id), .pos = p.pos, .yaw = p.yaw, .slots = NO_SLOTS });
    for (int i = 0; i < maxi(S->piece_top, before); i++) if (S->pieces[i].used && S->pieces[i].def == piece_of(id) && v3_dist(S->pieces[i].pos, p.pos) < 0.1f) return (u32)i;
    printf("  %s was not built: %s\n", id, p.why ? p.why : "");
    return NONE32;
}
static void use(int c, u32 who, u32 piece_) {
    O.in[c] = look_at(S, who, v3_add(S->pieces[piece_].pos, v3(0, 0.4f, 0)));
    online_run(&O, 24);
    send(c, (sim_cmd){ .kind = CMD_USE_PIECE, .a = piece_, .slots = NO_SLOTS });
}
static void test_own(void) {
    start(40, 0.02f, (server_config){ 0 });
    sim *const wa = O.world[A], *const wb = O.world[B];
    player *const ada = &S->players[pa], *const bob = &S->players[pb];
    const int plank = item_of("plank"), torch = item_of("torch");
    ada->cheats.build_free = bob->cheats.build_free = 1;
    const u32 chest = built_by(A, pa, "chest_wood", v3_add(ada->body.pos, v3(-1, 0.1f, -3)));
    CHECK(chest != NONE32 && S->pieces[chest].device != NONE16);
    if (chest == NONE32) { stop(); return; }
    const u32 k = S->devices[S->pieces[chest].device].container;
    CHECK(k < MAX_CONTAINERS && S->containers[k].used);

    /* What is in a chest that nobody looks into is told to nobody */
    S->containers[k].slot[3] = stack_make(&C, plank, 37, 77);
    online_run(&O, SIM_HZ);
    CHECK(wa->containers[k].used && wb->containers[k].used && wa->containers[k].slots == S->containers[k].slots && stack_empty(&wa->containers[k].slot[3]) && stack_empty(&wb->containers[k].slot[3]), "a shut chest");
    /* ... but for her whose chest it is, who draws on it from where she stands: kept apart from the containers */
    CHECK(wa->stock_told->count == 1 && wa->stock_told->box[0] == k && wa->stock_told->slot[0][3].item == plank && wa->stock_told->slot[0][3].count == 37 && wa->stock_told->slot[0][3].quality == 77 && !wb->stock_told->count, "what the chests hold: hers to know, not his");
    /* She opens it: she sees it, he does not */
    use(A, pa, chest);
    CHECK(ada->open_container == k || ada->open_device == S->pieces[chest].device, "the chest is open on the server");
    CHECK(wa->containers[k].slot[3].item == plank && wa->containers[k].slot[3].count == 37 && wa->containers[k].slot[3].quality == 77 && stack_empty(&wb->containers[k].slot[3]), "open: hers to see, not his");
    CHECK(!online_differs(S, wa, pa, 5), "her copy with the chest open");
    /* Something is put in by somebody else meanwhile */
    S->containers[k].slot[5] = stack_make(&C, torch, 1, 50);
    online_run(&O, 24);
    CHECK(wa->containers[k].slot[5].item == torch, "news of an open chest");
    /* She takes the planks */
    send(A, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 203, .slots = NO_SLOTS });
    CHECK(slots_count(ada->bag, BAG_SLOTS, plank) == 37 && slots_count(wa->players[pa].bag, BAG_SLOTS, plank) == 37 && stack_empty(&wa->containers[k].slot[3]), "37 planks in her bag, on the server %d, at hers %d",
          slots_count(ada->bag, BAG_SLOTS, plank), slots_count(wa->players[pa].bag, BAG_SLOTS, plank));
    CHECK(!slots_count(wb->players[pa].bag, BAG_SLOTS, plank), "Bob knows what she holds, not what she carries");
    /* Shut: no more news of what is in it */
    send(A, (sim_cmd){ .kind = CMD_CLOSE, .slots = NO_SLOTS });
    S->containers[k].slot[6] = stack_make(&C, torch, 2, 50);
    online_run(&O, SIM_HZ);
    CHECK(ada->open_container == NONE32 && wa->players[pa].open_container == NONE32 && wa->players[pa].open_device == NONE32 && stack_empty(&wa->containers[k].slot[6]), "shut again");
    CHECK(wa->stock_told->count == 1 && wa->stock_told->slot[0][6].count == 2 && !wb->stock_told->count, "her stock goes on");
    /* What she built is hers and her crew's. He walks over, and his own copy of the rules says no before the server must:
     * whose it is and how it is locked came with the piece, who she is with the people */
    put_player(S, pb, ada->body.pos.x + 1, ada->body.pos.z);
    online_run(&O, 30);
    const u32 her = person_of(S, pa), him = person_of(S, pb);
    CHECK(her < MAX_PEOPLE && him < MAX_PEOPLE && S->pieces[chest].owner == her && wb->pieces[chest].owner == her && wb->pieces[chest].lock == LOCK_CREW && wa->pieces[chest].owner == her, "whose the chest is, on all three");
    CHECK(person_of(wb, pb) == him && person_of(wb, pa) == her && person_of(wa, pa) == her && person_of(wa, pb) == him && !strcmp(wb->people[her].name, "Ada") && !strcmp(wa->people[him].name, "Bob"), "who is who");
    CHECK(sim_may(S, pa, chest, RIGHT_USE) && sim_may(wa, pa, chest, RIGHT_USE) && sim_may(wa, pa, chest, RIGHT_LOCK) && !sim_may(S, pb, chest, RIGHT_USE) && !sim_may(wb, pb, chest, RIGHT_USE) && !sim_may(wb, pb, chest, RIGHT_CHANGE), "the rules, asked at home");
    use(B, pb, chest);
    CHECK(bob->open_container == NONE32 && bob->open_device == NONE32 && stack_empty(&wb->containers[k].slot[6]), "shut to him");
    /* She opens it to everybody: he knows within the half second, and looks */
    send(A, (sim_cmd){ .kind = CMD_LOCK, .a = chest, .b = LOCK_ALL, .slots = NO_SLOTS });
    online_run(&O, 30);
    CHECK(S->pieces[chest].lock == LOCK_ALL && wb->pieces[chest].lock == LOCK_ALL && sim_may(wb, pb, chest, RIGHT_USE) && !sim_may(wb, pb, chest, RIGHT_LOCK), "open to all, the lock still hers");
    use(B, pb, chest);
    CHECK(wb->containers[k].slot[6].item == torch && wb->containers[k].slot[6].count == 2 && !online_differs(S, wb, pb, 5), "his turn at the chest");
    CHECK(!wb->stock_told->count, "open to him, but not his to draw on");
    send(B, (sim_cmd){ .kind = CMD_CLOSE, .slots = NO_SLOTS });

    /* Crafting by hand: the queue shows, then the planks */
    player_give(S, pa, stack_make(&C, item_of("log"), 2, 50));
    const int before = slots_count(ada->bag, BAG_SLOTS, plank);
    send(A, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)content_find_recipe(&C, "plank"), .n = 2, .b = NONE32, .slots = NO_SLOTS });
    CHECK(ada->craft[0].count > 0 && wa->players[pa].craft[0].count == ada->craft[0].count && wa->players[pa].craft[0].recipe == ada->craft[0].recipe, "the queue: %d on the server, %d at hers", ada->craft[0].count, wa->players[pa].craft[0].count);
    float shown = 0;
    for (int t = 0; t < 8 * SIM_HZ; t++) { online_step(&O); shown = maxf(shown, wa->players[pa].craft[0].progress); }
    CHECK(shown > 2 && slots_count(ada->bag, BAG_SLOTS, plank) == before + 4 && slots_count(wa->players[pa].bag, BAG_SLOTS, plank) == before + 4 && !wa->players[pa].craft[0].count, "the bar went to %.1f s; %d planks more at hers",
          (double)shown, slots_count(wa->players[pa].bag, BAG_SLOTS, plank) - before);
    CHECK(wa->players[pa].stats.crafted == ada->stats.crafted && fabsf(wa->players[pa].skill[SKILL_CRAFTING] - ada->skill[SKILL_CRAFTING]) < 0.01f, "what she has made and learnt");

    /* A bed, a night: sleeping is a rest, and the night is as long as it is */
    const u32 bed = built_by(A, pa, "bed_roll", v3_add(ada->body.pos, v3(2, 0.1f, 3)));
    CHECK(bed != NONE32);
    if (bed != NONE32) {
        use(A, pa, bed);
        CHECK(ada->bed_piece == bed && wa->players[pa].bed_piece == bed, "her bed");
        S->players[pa].worn[WEAR_TORSO] = stack_make(&C, content_find_item(&C, "coat_fur"), 1, 50);      /* under the open sky it takes one */
        while (day_fraction(S->time) < 0.85f) S->time += 600;
        online_run(&O, SIM_HZ);
        O.in[A] = look_at(S, pa, v3_add(S->pieces[bed].pos, v3(0, 0.2f, 0)));
        send(A, (sim_cmd){ .kind = CMD_SLEEP, .slots = NO_SLOTS });
        const double t0 = S->time;
        online_run(&O, 5 * SIM_HZ);
        CHECK(ada->life.sleeping && wa->players[pa].life.sleeping, "asleep: %d on the server, %d at hers", ada->life.sleeping, wa->players[pa].life.sleeping);
        CHECK(fabs(S->time - t0 - 5.0) < 0.01 && fabs(wa->time - S->time) < 0.3 && fabs(wb->time - S->time) < 0.3, "five seconds asleep are %.2f s of the night; her clock is %.2f s off", S->time - t0, wa->time - S->time);
        O.in[A].jump = 1;
        online_run(&O, 30);
        O.in[A].jump = 0;
        CHECK(!ada->life.sleeping && !wa->players[pa].life.sleeping, "up again");
    }

    /* Death: what she carried lies where she fell, for her alone; then she is back */
    put_player(S, pb, ada->body.pos.x + 2, ada->body.pos.z + 1);
    online_run(&O, 30);
    const vec3 fell = ada->body.pos;
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    online_run(&O, 40);
    int left = -1;
    for (int i = S->layout->loot_count; i < S->container_top; i++) if (S->containers[i].used && S->containers[i].kind == 2 && S->containers[i].player == pa) left = i;
    CHECK(ada->life.dead && wa->players[pa].life.dead && (client_acts(O.cl[B], pa) & ACT_DEAD), "dead: %d on the server, %d at hers, Bob sees %x", ada->life.dead, wa->players[pa].life.dead, client_acts(O.cl[B], pa));
    CHECK(left >= 0 && wa->containers[left].used && wa->containers[left].kind == 2 && wa->containers[left].body != PHYS_NONE && wb->containers[left].used && wb->containers[left].body != PHYS_NONE, "what she left lies there on both");
    CHECK(!slots_count(wa->players[pa].bag, BAG_SLOTS, plank) && !online_differs(S, wa, pa, 5), "her bag is empty at hers too");
    if (left >= 0) {
        /* he may look at it, not into it */
        O.in[B] = look_at(S, pb, v3_add(S->containers[left].pos, v3(0, 0.2f, 0)));
        online_run(&O, 24);
        send(B, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS });
        int any = 0;
        for (int i = 0; i < CONTAINER_SLOTS; i++) any += !stack_empty(&wb->containers[left].slot[i]);
        CHECK(bob->open_container != (u32)left && !any, "what the dead left is not Bob's to open (he looks at a %d)", bob->target.kind);
    }
    send(A, (sim_cmd){ .kind = CMD_RESPAWN, .slots = NO_SLOTS });
    online_run(&O, 30);
    CHECK(!ada->life.dead && !wa->players[pa].life.dead && v3_dist(wa->players[pa].body.pos, ada->body.pos) < 0.2f && !(client_acts(O.cl[B], pa) & ACT_DEAD), "back: %.2f m from where the server has her", (double)v3_dist(wa->players[pa].body.pos, ada->body.pos));
    if (left >= 0) {
        /* she walks back and takes her things */
        put_player(S, pa, fell.x + 0.8f, fell.z + 0.8f);
        online_run(&O, 30);
        O.in[A] = look_at(S, pa, v3_add(S->containers[left].pos, v3(0, 0.2f, 0)));
        online_run(&O, 24);
        send(A, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS });
        int any = 0;
        for (int i = 0; i < CONTAINER_SLOTS; i++) any += !stack_empty(&wa->containers[left].slot[i]);
        CHECK(ada->open_container == (u32)left && any > 0, "her own things: open %u, %d stacks to see (she looks at a %d)", ada->open_container, any, ada->target.kind);
    }
    online_run(&O, 30);
    CHECK(!online_differs(S, wa, pa, 5) && !online_differs(S, wb, pb, 5), "both copies at the end");
    stop();
}

/* --- the chests around: what a client is told of them, and what it makes of it --- */
static int log_stock(const sim *w, u32 who, int item) { static stock_list k; stock_open(w, who, &k); return stock_count(&k, item); }

static void test_chests(float loss) {
    start(60, loss, (server_config){ 0 });
    sim *const wa = O.world[A], *const wb = O.world[B];
    player *const ada = &S->players[pa], *const bob = &S->players[pb];
    const int log = item_of("log"), plank = item_of("plank");
    const int wait = loss > 0 ? 3 * SIM_HZ : 40;
    ada->cheats.build_free = 1;
    enum { MANY = 5 };
    u32 chest[MANY], k[MANY];
    for (int i = 0; i < MANY; i++) {
        chest[i] = built_by(A, pa, i ? "chest_wood" : "locker", v3_add(ada->body.pos, v3(1.1f * (float)i - 2, 0.1f, -3)));
        CHECK(chest[i] != NONE32, "chest %d", i);
        if (chest[i] == NONE32) { stop(); return; }
        k[i] = S->devices[S->pieces[chest[i]].device].container;
    }
    ada->cheats.build_free = 0;
    /* Full to the brim, in one tick, of things put together from others: more than one message holds */
    long all = 0;
    for (int i = 0; i < MANY; i++) {
        container *const full = &S->containers[k[i]];
        full->slots = CONTAINER_SLOTS;
        for (int q = 0; q < CONTAINER_SLOTS; q++) {
            item_stack *const st = &full->slot[q];
            *st = stack_make(&C, q % 2 ? log : plank, 1 + q, 20 + q);
            st->durability = (u16)(40000 + i * 100 + q); st->charge = (u16)(50000 + i * 100 + q);
            for (int part = 0; part < STACK_PARTS; part++) st->parts[part] = (typeof(st->parts[part])){ .item = (u16)plank, .material = st->material, .quality = (u8)(q + part) };
            all += q % 2 ? 1 + q : 0;
        }
    }
    /* and one thing in it that is found again on the wire */
    item_stack mark = stack_make(&C, plank, 9, 61);
    mark.durability = 51234; mark.charge = 43210;
    S->containers[k[0]].slot[8] = mark;
    u8 wire[32];
    bitio w = bits_writer(wire, sizeof wire);
    memset(wire, 0, sizeof wire);
    proto_stack_x(&w, &mark, 0);
    tapes_clear();
    server_stats was, before, after;
    server_get_stats(O.sv, &was);
    online_run(&O, wait);
    CHECK(log_stock(S, pa, log) == all && log_stock(wa, pa, log) == all && !log_stock(wb, pb, log), "%ld logs: %d on the server, %d at hers, %d at his", all, log_stock(S, pa, log), log_stock(wa, pa, log), log_stock(wb, pb, log));
    CHECK(!online_differs(S, wa, pa, 5) && tape_has(&g_tape[pa], wire, 8) && !tape_has(&g_tape[pb], wire, 8), "told to her, and to nobody else");
    /* Nothing changes: nothing is told */
    server_get_stats(O.sv, &before);
    online_run(&O, 3 * SIM_HZ);
    server_get_stats(O.sv, &after);
    CHECK(before.own_parts[12] >= was.own_parts[12] + 2 && after.own_parts[12] == before.own_parts[12], "%llu messages, then %llu", (unsigned long long)(before.own_parts[12] - was.own_parts[12]), (unsigned long long)(after.own_parts[12] - before.own_parts[12]));

    /* She makes planks and a wall with nothing in her bag and every chest shut */
    for (int i = 0; i < BAG_SLOTS; i++) ada->bag[i] = EMPTY_STACK;
    online_run(&O, wait);
    const int saw = content_find_recipe(&C, "plank");
    const char *why;
    CHECK(recipe_can(wa, pa, saw, NONE32, 0, &why), "%s", why);
    send(A, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)saw, .n = 3, .b = NONE32, .slots = NO_SLOTS });
    online_run(&O, wait);
    const int used = 3 * C.recipes[saw].inputs[0].count;
    CHECK(ada->craft[0].count > 0 && log_stock(S, pa, log) == all - used && log_stock(wa, pa, log) == all - used, "%d of %ld logs left there, %d here", log_stock(S, pa, log), all, log_stock(wa, pa, log));
    CHECK(!online_differs(S, wa, pa, 5), "after that");
    /* The two become a crew: he is told. She makes one private: he forgets it. He walks off: he forgets the rest */
    crew_up(S, &(driver){ 0 }, "Two", (const u32[]){ pa, pb }, 2);
    online_run(&O, wait + 30);
    CHECK(log_stock(wb, pb, log) == all - used && wb->stock_told->count == MANY && !online_differs(S, wb, pb, 5), "his as well: %d", log_stock(wb, pb, log));
    S->pieces[chest[0]].lock = LOCK_PRIVATE;
    online_run(&O, wait + 30);
    CHECK(wb->stock_told->count == MANY - 1 && wa->stock_told->count == MANY && log_stock(wb, pb, log) == log_stock(S, pb, log) && log_stock(wb, pb, log) < log_stock(wa, pa, log), "private");
    put_player(S, pb, bob->body.pos.x + 45, bob->body.pos.z);
    online_run(&O, wait);
    CHECK(!wb->stock_told->count && !log_stock(wb, pb, log), "out of reach");
    put_player(S, pb, ada->body.pos.x + 3, ada->body.pos.z);
    S->containers[k[1]].slot[1] = stack_make(&C, log, 40, 50);
    online_run(&O, wait);
    CHECK(wb->stock_told->count == MANY - 1 && log_stock(wb, pb, log) == log_stock(S, pb, log) && !online_differs(S, wb, pb, 5), "and back");
    /* One is taken apart: its number may be another's in a moment */
    piece_destroy(S, chest[1], NOBODY);
    online_run(&O, wait);
    CHECK(wa->stock_told->count == MANY - 1 && log_stock(wa, pa, log) == log_stock(S, pa, log), "one less");
    /* She comes again: the same is told anew */
    online_again(&O, A);
    for (int i = 0; i < 20 * SIM_HZ && online_playing(&O) < 2; i++) online_step(&O);
    online_run(&O, 2 * SIM_HZ);
    CHECK(O.world[A]->stock_told->count == MANY - 1 && log_stock(O.world[A], pa, log) == log_stock(S, pa, log) && !online_differs(S, O.world[A], pa, 5), "told anew");
    printf("  chests around at %.0f%% loss: hers and her crew's are known from afar, to nobody else; %.1f kB for five full chests of the dearest things, in %d messages\n", (double)loss * 100, (double)(before.own_bytes - was.own_bytes) / 1000, (int)(before.own_parts[12] - was.own_parts[12]));
    stop();
}

/* --- the console of somebody else's world: the server does it, for its admins --- */
static int answered(int c, const char *line, const char *expect) {
    proto_chat got = { 0 };
    while (client_chat_next(O.cl[c], &got)) { }
    client_admin(O.cl[c], line);
    online_run(&O, c == A ? 30 : 100);                 /* a player is heard as often as in chat */
    const int heard = client_chat_next(O.cl[c], &got) && got.kind == CHAT_SERVER && got.from == MAX_PLAYERS;
    if (!heard || (expect && !strstr(got.text, expect))) { printf("  '%s' was answered with '%s'\n", line, heard ? got.text : "(nothing)"); return 0; }
    return 1;
}
static void test_admin(void) {
    sec_identity ada_key;
    u8 seed[32] = { 0, 0, 77 };                         /* as online_join makes the first client's */
    sec_identity_from_seed(&ada_key, seed);
    start(40, 0.02f, (server_config){ .admins = (const u8 (*)[SEC_KEY])ada_key.pk, .admin_count = 1 });
    sim *const wa = O.world[A], *const wb = O.world[B];
    player *const ada = &S->players[pa], *const bob = &S->players[pb];
    const int plank = item_of("plank");
    server_stats st;
    CHECK(client_info(O.cl[A])->role == ROLE_ADMIN && client_info(O.cl[B])->role == ROLE_PLAYER, "roles on the cards: %d and %d", client_info(O.cl[A])->role, client_info(O.cl[B])->role);

    /* Bob asks: nothing happens, whatever he asks for */
    static const char *const asked[] = { "give plank 30", "god 1", "noclip 1", "build.free 1", "craft.free 1", "tp 900 900", "time 3", "weather acid 600", "research all", "insight 5000", "kill", "spawn bear 5", "climate 5", "place foundation_wood", "ai.freeze 1", "raid 100" };
    const double t0 = S->time;
    const vec3 stood = bob->body.pos;
    const int creatures = 0;                            /* bears, that is: the world brings its own animals meanwhile */
    int pieces = 0;
    for (int i = 0; i < S->piece_top; i++) pieces += S->pieces[i].used;
    for (size_t i = 0; i < COUNT(asked); i++) CHECK(answered(B, asked[i], "Only the server's admins"), "%s", asked[i]);
    int creatures_now = 0, pieces_now = 0, knows = 0;
    for (int i = 0; i < S->creature_top; i++) creatures_now += S->creatures[i].used && S->creatures[i].def == content_find_creature(&C, "bear");
    for (int i = 0; i < S->piece_top; i++) pieces_now += S->pieces[i].used;
    for (int i = 0; i < C.research_count; i++) knows += bob->known[i] != 0 && !S->players[pa].known[i];
    server_get_stats(O.sv, &st);
    CHECK(st.admin == 0 && st.admin_refused == COUNT(asked), "%llu refused, %llu done", (unsigned long long)st.admin_refused, (unsigned long long)st.admin);
    CHECK(!slots_count(bob->bag, BAG_SLOTS, plank) && !bob->cheats.god && !bob->cheats.noclip && !bob->cheats.build_free && !bob->cheats.craft_free && v3_dist(bob->body.pos, stood) < 1 && S->time - t0 < 60 && !knows && bob->insight < 5000
          && creatures_now == creatures && pieces_now == pieces && S->climate_stage == 0 && !S->cheats.no_ai, "a player's console changed the world: %d planks, moved %.1f m, %.0f s, knows %d, insight %u, bears %d/%d, pieces %d/%d", slots_count(bob->bag, BAG_SLOTS, plank), (double)v3_dist(bob->body.pos, stood), S->time - t0, knows, bob->insight, creatures_now, creatures, pieces_now, pieces);

    /* Ada is an admin: the same words are carried out, on the server, and her copy follows */
    CHECK(answered(A, "give plank 30", "30 plank"));
    CHECK(slots_count(ada->bag, BAG_SLOTS, plank) == 30 && slots_count(wa->players[pa].bag, BAG_SLOTS, plank) == 30, "30 planks: %d on the server, %d at hers", slots_count(ada->bag, BAG_SLOTS, plank), slots_count(wa->players[pa].bag, BAG_SLOTS, plank));
    CHECK(answered(A, "god 1", "god mode on") && ada->cheats.god);
    player_hurt(S, pa, 1000, ada->body.pos, HARM_NONE);
    online_run(&O, 30);
    CHECK(!ada->life.dead && !wa->players[pa].life.dead, "nothing hurts her");
    CHECK(answered(A, "god 0", "god mode off") && !ada->cheats.god);
    CHECK(answered(A, "build.free", "free building on") && ada->cheats.build_free && wa->players[pa].cheats.build_free, "her build menu knows");
    CHECK(answered(A, "tp 300 260", "at 300 260"));
    online_run(&O, 60);
    CHECK(fabsf(ada->body.pos.x - 300) < 1 && fabsf(ada->body.pos.z - 260) < 1 && v3_dist(wa->players[pa].body.pos, ada->body.pos) < 0.2f, "moved: the server has her at %.1f %.1f, she herself %.2f m from there",
          (double)ada->body.pos.x, (double)ada->body.pos.z, (double)v3_dist(wa->players[pa].body.pos, ada->body.pos));
    CHECK(answered(A, "tp 206 203", "at 206 203"));
    online_run(&O, 60);
    CHECK(answered(A, "time 3", "3.00 h"));
    online_run(&O, 60);
    CHECK(fabsf(day_fraction(S->time) * 24 - 3) < 0.1f && fabs(wa->time - S->time) < 0.5 && fabs(wb->time - S->time) < 0.5, "three in the morning for everybody: %.2f s and %.2f s off", wa->time - S->time, wb->time - S->time);
    CHECK(answered(A, "weather acid 600", "acid"));
    online_run(&O, 60);
    CHECK(S->weather.kind == WEATHER_ACID_RAIN && wa->weather.kind == WEATHER_ACID_RAIN && wb->weather.kind == WEATHER_ACID_RAIN, "acid rain: %d on the server, %d and %d shown", S->weather.kind, wa->weather.kind, wb->weather.kind);
    CHECK(answered(A, "weather clear 600", "clear"));
    CHECK(answered(A, "research all", "everything"));
    online_run(&O, 30);
    CHECK(!memcmp(wa->players[pa].known, ada->known, sizeof ada->known) && ada->known[C.research_count - 1], "she knows it all, and knows that she does");
    CHECK(answered(A, "ai.freeze 1", "frozen on") && S->cheats.no_ai);
    O.in[A] = look_at(S, pa, v3_add(bob->body.pos, v3(0, 1, 0)));
    online_run(&O, 30);
    CHECK(answered(A, "spawn wolf 3", "3 wolf"));
    online_run(&O, 60);
    int wolves = 0, shown = 0;
    for (int i = 0; i < S->creature_top; i++) if (S->creatures[i].used && S->creatures[i].def == content_find_creature(&C, "wolf") && S->creatures[i].mode != CM_DEAD) { wolves++; shown += wb->creatures[i].used; }
    CHECK(wolves >= 3 && shown >= 3, "%d wolves, %d of them at Bob's", wolves, shown);
    CHECK(answered(A, "kill", "creatures"));
    online_run(&O, 30);
    int alive = 0;
    for (int i = 0; i < S->creature_top; i++) alive += S->creatures[i].used && S->creatures[i].mode != CM_DEAD;
    CHECK(!alive, "%d still live", alive);
    CHECK(answered(A, "place foundation_wood 0 0 -6", "foundation_wood"));
    online_run(&O, 60);
    int placed = -1;
    for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used && S->pieces[i].def == piece_of("foundation_wood")) placed = i;
    CHECK(placed >= 0 && wa->pieces[placed].used && wb->pieces[placed].used, "built from the console");
    /* What makes no sense is answered and does nothing */
    char big[PROTO_CHAT];
    memset(big, 'x', sizeof big - 1); big[sizeof big - 1] = 0; memcpy(big, "give ", 5);
    CHECK(answered(A, "give", "give <item>") && answered(A, "give nothing_like_this", "give <item>") && answered(A, "give plank nan", "not a number") && answered(A, "tp 1e40 5", "not a number") && answered(A, "open the gate", "does not know")
          && answered(A, big, "give <item>") && answered(A, "tp -99999 99999", "at ") && answered(A, "place foundation_wood 1e9 1e9 1e9 1e9", "foundation_wood") && answered(A, "spawn wolf 100000", "wolf") && answered(A, "\"\" \"\" \"", 0), "nonsense");
    CHECK(fabsf(ada->body.pos.x) <= WORLD_HALF && fabsf(ada->body.pos.z) <= WORLD_HALF && isfinite(ada->body.pos.y), "inside the world still");
    CHECK(answered(A, "kill", "creatures") && answered(A, "tp 206 203", "at "));
    online_run(&O, 90);
    CHECK(!online_differs(S, wa, pa, 5) && !online_differs(S, wb, pb, 5), "both copies after all that");
    server_get_stats(O.sv, &st);
    CHECK(st.admin >= 25 && st.admin_refused == COUNT(asked), "%llu lines carried out", (unsigned long long)st.admin);
    stop();
}

/* --- what is behind cover is not told, and comes before it shows --- */
static void test_hidden(void) {
    start(40, 0, (server_config){ 0 });
    vec3 seen;
    /* A wall 60 m long, 30 m north of Ada. Bob far behind its middle. */
    wall(v3(170, 20, 170), v3(230, 20, 170), 12);
    put_player(S, pb, 200, 110);
    O.in[A] = look_at(S, pa, S->players[pb].body.pos);
    online_run(&O, INTEREST_HIDE_TICKS + 2 * SIM_HZ);
    CHECK(!in_sight(pa, pb) && !server_interest(O.sv, pa)->see_player[pb] && !client_shown(O.cl[A], NK_PLAYER, pb, 0) && !O.world[A]->players[pb].used, "Bob behind the wall is nobody's business");
    CHECK(!client_shown(O.cl[B], NK_PLAYER, pa, 0), "and neither is Ada his");
    /* He runs out past its end. She knows of him before the first straight line to him is free. */
    int known_at = -1, visible_at = -1;
    for (int t = 0; t < 30 * SIM_HZ && visible_at < 0; t++) {
        O.in[B] = (sim_input){ .yaw = -PI_F / 2, .move_z = -1, .sprint = 1 };       /* east, along the wall */
        online_step(&O);
        if (known_at < 0 && client_shown(O.cl[A], NK_PLAYER, pb, 0)) known_at = t;
        if (in_sight(pa, pb)) visible_at = t;
    }
    CHECK(visible_at > 3 * SIM_HZ, "he was hidden for a while: %d", visible_at);
    CHECK(known_at >= 0 && known_at < visible_at, "known at tick %d, in sight at %d", known_at, visible_at);
    CHECK(visible_at - known_at < 4 * SIM_HZ, "but not long before: %d ticks", visible_at - known_at);
    online_run(&O, 30);
    CHECK(client_shown(O.cl[A], NK_PLAYER, pb, &seen) && v3_dist(seen, S->players[pb].body.pos) < 1.5f);
    /* Close by there is no hiding: steps are heard through a wall */
    put_player(S, pb, 200, 180); put_player(S, pa, 200, 160);
    O.in[B] = (sim_input){ 0 };
    online_run(&O, INTEREST_HIDE_TICKS + 2 * SIM_HZ);
    CHECK(!in_sight(pa, pb) && client_shown(O.cl[A], NK_PLAYER, pb, 0), "20 m apart, a wall between");
    /* Out of range altogether */
    put_player(S, pb, 200 + INTEREST_RANGE + 40, 400); put_player(S, pa, 200, 400);
    online_run(&O, 2 * SIM_HZ);
    CHECK(in_sight(pa, pb) && !client_shown(O.cl[A], NK_PLAYER, pb, 0), "290 m apart on open ground");
    stop();
}

/* --- nothing secret leaves --- */
static void scene_of_secrets(int rich, u64 *hash_a, u64 *hash_b, u64 *rng_seen, int *rng_count) {
    start(20, 0, (server_config){ 0 });
    player *const b = &S->players[pb];
    /* What is Bob's alone: his body's numbers, what he carries and has learnt. In his hand is the torch both times */
    b->hotbar = 0;
    b->life.health = rich ? 43.21f : 100; b->life.food = rich ? 17.5f : 80; b->life.water = rich ? 9.75f : 80; b->life.radiation = rich ? 22.5f : 0;
    for (int i = 1; i < 12; i++) b->bag[i] = rich ? stack_make(&C, i % 2 ? item_of("torch") : item_of("helmet_scrap"), 1, 77) : EMPTY_STACK;
    if (rich) { memset(b->studied, 1, 40); b->stats.kills = 0x4b1d4b1d; b->stats.distance = 7654.25f; }
    for (int t = 0; t < 12 * SIM_HZ; t++) {
        O.in[A] = (sim_input){ .yaw = 0.01f * (float)t, .move_z = -1, .jump = t % 200 == 50 };
        online_step(&O);
        if (t % 97 == 0 && *rng_count < 32) rng_seen[(*rng_count)++] = S->rng.state;
    }
    *hash_a = g_tape[pa].hash; *hash_b = g_tape[pb].hash;
}
static void test_secrets(void) {
    u64 a1, b1, a2, b2, dice[64];
    int n = 0;
    scene_of_secrets(1, &a1, &b1, dice, &n);
    /* Searched for in everything that went to anybody: the server's secret and its dice */
    const u64 secret = S->secret;
    const float health = 43.21f, distance = 7654.25f;
    const u32 kills = 0x4b1d4b1d;
    size_t total = 0;
    CHECK(secret != 0 && S->rng.state != 0);
    for (int who = 0; who <= MAX_PLAYERS; who++) {
        const tape *t = &g_tape[who];
        total += t->len;
        CHECK(!tape_has(t, &secret, sizeof secret), "the secret went to %d", who);
        for (int i = 0; i < n; i++) CHECK(!tape_has(t, &dice[i], sizeof dice[i]), "the dice went to %d", who);
        CHECK(!tape_has(t, &S->rng.state, sizeof S->rng.state), "the dice went to %d", who);
        /* his record is his to read since he is told his own counts: it goes to him and to nobody else */
        if (who != (int)pb) CHECK(!tape_has(t, &kills, sizeof kills) && !tape_has(t, &distance, sizeof distance), "Bob's record went to %d", who);
        if (who != (int)pb) CHECK(!tape_has(t, &health, sizeof health), "Bob's health went to %d", who);
    }
    /* The search does find what is there: Ada's own position was sent to her as it is */
    const vec3 at = S->players[pa].body.pos;
    CHECK(total > 20000 && g_tape[pa].messages > 200, "%zu bytes", total);
    O.in[A] = (sim_input){ 0 };
    online_run(&O, SIM_HZ);
    CHECK(v3_dist(at, S->players[pa].body.pos) > 0.01f && tape_has(&g_tape[pa], &S->players[pa].body.pos.x, 4) && tape_has(&g_tape[pa], &S->players[pa].body.pos.z, 4), "the search is blind");
    stop();
    /* The same minutes again, with a Bob who owns nothing and is in full health: what Ada is sent is the same, bit for
     * bit. Whatever of his differs between the two never reached her in any form. */
    scene_of_secrets(0, &a2, &b2, dice, &n);
    CHECK(a1 == a2, "what Ada was sent depends on what is Bob's alone");
    CHECK(b1 != b2, "and Bob himself is told of it");
    stop();
}

/* --- when the server disagrees --- */
static void test_corrections(void) {
    start(60, 0, (server_config){ 0 });
    const sim *const wa = O.world[A];
    O.in[A] = (sim_input){ .yaw = 0.3f, .move_z = -1 };
    online_run(&O, 2 * SIM_HZ);
    client_reset_stats(O.cl[A]);
    online_run(&O, 2 * SIM_HZ);
    CHECK(client_predict(O.cl[A])->corrections == 0, "walking straight needs no correction");
    /* Something pushes her 0.8 m aside: one correction, taken up over a few frames, never as a jump */
    S->players[pa].body.pos.x += 0.8f;
    float step_max = 0, off_max = 0;
    vec3 before = wa->players[pa].body.pos;
    for (int t = 0; t < SIM_HZ; t++) {
        online_step(&O);
        const vec3 now = wa->players[pa].body.pos;
        step_max = maxf(step_max, v3_dist(now, before));
        off_max = maxf(off_max, v3_len(client_predict(O.cl[A])->offset));
        before = now;
    }
    const predict *p = client_predict(O.cl[A]);
    CHECK(p->corrections >= 1 && p->corrections <= 3 && p->snaps == 0 && p->error_max > 0.7f && p->error_max < 0.9f, "%llu corrections, largest %.2f", (unsigned long long)p->corrections, (double)p->error_max);
    CHECK(off_max > 0.5f && step_max < 0.25f, "largest step on screen %.3f m in a tick", (double)step_max);
    CHECK(v3_len(p->offset) < 0.01f && v3_dist(wa->players[pa].body.pos, p->truth) < 0.01f, "taken up after a second: %.3f left", (double)v3_len(p->offset));
    O.in[A] = (sim_input){ .yaw = 0.3f };
    online_run(&O, SIM_HZ);
    CHECK(v3_dist(wa->players[pa].body.pos, S->players[pa].body.pos) < 0.01f, "%.3f", (double)v3_dist(wa->players[pa].body.pos, S->players[pa].body.pos));
    /* Moved far (a respawn): there at once */
    client_reset_stats(O.cl[A]);
    put_player(S, pa, 500, 500);
    online_run(&O, 30);
    CHECK(client_predict(O.cl[A])->snaps >= 1 && v3_dist(wa->players[pa].body.pos, S->players[pa].body.pos) < 0.01f);
    /* An input the server never got (two seconds of silence on the line, then on): she is put back where the server has
     * her, and both agree again */
    O.in[A] = (sim_input){ .yaw = 0.3f, .move_z = -1 };
    online_run(&O, SIM_HZ);
    net_sim_link(O.net, &(net_link){ .delay_ms = 60, .loss = 1 });
    online_run(&O, 2 * SIM_HZ);
    net_sim_link(O.net, &(net_link){ .delay_ms = 60 });
    online_run(&O, 3 * SIM_HZ);
    O.in[A] = (sim_input){ .yaw = 0.3f };
    online_run(&O, 2 * SIM_HZ);
    CHECK(online_playing(&O) == 2 && v3_dist(wa->players[pa].body.pos, S->players[pa].body.pos) < 0.01f, "after the silence %.3f m apart", (double)v3_dist(wa->players[pa].body.pos, S->players[pa].body.pos));
    stop();
}

/* --- hits count where the attacker saw the target --- */
static int fight(int rewind, float delay_ms, int rifle, int *swings) {
    start(delay_ms, 0, (server_config){ .rules = { .pvp = 1 }, .no_rewind = !rewind });
    const sim *const wa = O.world[A];
    put_player(S, pa, 300, 300); put_player(S, pb, 300, rifle ? 285 : 298.6f);
    if (rifle) { S->players[pa].bag[0] = stack_make(&C, item_of("rifle_bolt"), 1, 60); S->players[pa].hotbar = 0; }
    online_run(&O, SIM_HZ);
    int hits = 0;
    *swings = 0;
    for (int t = 0; t < 30 * SIM_HZ; t++) {
        /* Bob steps from side to side; Ada keeps her fist on where she sees him */
        O.in[B] = (sim_input){ .yaw = 0, .move_x = t / 14 % 2 ? 1 : -1 };
        sim_input in = look_at(wa, pa, v3_add(wa->players[pb].body.pos, v3(0, 1.2f, 0)));
        in.attack = rifle ? t % 90 < 4 : 1;
        in.aim = (u8)rifle;
        O.in[A] = in;
        online_step(&O);
        S->players[pb].life.health = 100;                /* he is to stay on his feet */
        if (rifle) S->players[pa].bag[0].charge = 5;
        for (int i = 0; i < S->event_count; i++) {
            hits += S->events[i].kind == EV_PLAYER_HURT && S->events[i].who == pb;
            *swings += S->events[i].kind == (rifle ? EV_SHOT : EV_SWING) && S->events[i].who == pa;
        }
    }
    server_stats st;
    server_get_stats(O.sv, &st);
    CHECK(rewind ? st.rewinds > 0 && st.rewind_ms_max <= GUARD_REWIND_MS : st.rewinds == 0, "%llu times back, at most %.0f ms", (unsigned long long)st.rewinds, (double)st.rewind_ms_max);
    CHECK(v3_dist(S->players[pb].body.pos, ground_at(S, 300, rifle ? 285 : 298.6f)) < 3, "everybody stands where they stood before the blow");
    stop();
    return hits;
}
static void test_rewind(void) {
    int swings_with, swings_without;
    const int with = fight(1, 50, 0, &swings_with), without = fight(0, 50, 0, &swings_without);
    printf("  fists on a dodging target at 100 ms round trip: %d of %d blows land with the look back, %d of %d without\n", with, swings_with, without, swings_without);
    CHECK(swings_with > 20 && with * 10 >= swings_with * 8, "%d of %d", with, swings_with);
    CHECK(without * 2 < with, "the test does not tell the two apart: %d against %d", without, with);
    /* A bullet flies: it has to pass everybody where the shooter saw them, not only leave the muzzle back then */
    int shots_with, shots_without;
    const int hit = fight(1, 50, 1, &shots_with), missed = fight(0, 50, 1, &shots_without);
    printf("  a rifle at 15 m: %d of %d bullets hit with the look back, %d of %d without\n", hit, shots_with, missed, shots_without);
    CHECK(shots_with >= 15 && hit * 10 >= shots_with * 8, "%d of %d", hit, shots_with);
    CHECK(missed * 2 < hit, "the test does not tell the two apart: %d against %d", missed, hit);
}

/* --- a decoy is a creature like any other --- */
static void test_decoy(void) {
    start(20, 0, (server_config){ .guard = { .watch = 1, .decoys = 1 } });
    const sim *const wa = O.world[A];
    guard *const g = server_guard(O.sv);
    wall(v3(100, 20, 180), v3(300, 20, 180), 14);       /* behind it there is room for things nobody sees */
    const int wolf = creature_spawn(S, creature_of("wolf"), ground_at(S, 210, 210), 0);
    guard_report(g, pa, EVI_LAG_SWITCH, 3);              /* something made her a suspect */
    CHECK(guard_verdict(g, pa) == VERDICT_SUSPECT && wolf >= 0);
    int fake = -1, seen_ticks = 0, never_in_sight = 1;
    float off = 0;
    for (int t = 0; t < 100 * SIM_HZ && seen_ticks < 5 * SIM_HZ; t++) {
        online_step(&O);
        const guard_decoy *d = guard_decoy_of(g, pa);
        if (!d) { if (seen_ticks) break; continue; }
        for (int i = 0; i < MAX_CREATURES && fake < 0; i++) if (wa->creatures[i].used && !S->creatures[i].used) fake = i;
        if (fake < 0) continue;
        seen_ticks++;
        off = maxf(off, v3_dist(wa->creatures[fake].body.pos, d->pos));
        never_in_sight &= !interest_sight(S, player_eye(S, pa), d->pos, 1.5f);
    }
    CHECK(fake >= 0 && seen_ticks >= 2 * SIM_HZ, "Ada's client was told of something that is not there for %d ticks", seen_ticks);
    if (fake >= 0) {
        const creature *c = &wa->creatures[fake];
        /* On her side it is a creature of a kind the game has, walking: nothing a real one would not also be */
        CHECK(c->def < C.creature_count && c->mode != CM_DEAD && off < 2.5f && never_in_sight, "kind %d, %.2f m off, in sight %d", c->def, (double)off, !never_in_sight);
        CHECK(fake == wolf + 1 || fake < wolf, "it has the number the next real creature would have got: %d", fake);
        CHECK(!O.world[B]->creatures[fake].used, "and only she is told");
    }
    /* When it ends it goes like any creature that walks away */
    for (int t = 0; t < 60 * SIM_HZ && guard_decoy_of(g, pa); t++) online_step(&O);
    online_run(&O, SIM_HZ);
    CHECK(!guard_decoy_of(g, pa) && fake >= 0 && !wa->creatures[fake].used);
    stop();
}

/* --- a line that loses a third of everything: what changes once still arrives, and so does "gone" --- */
static void test_loss(void) {
    start(40, 0.3f, (server_config){ 0 });
    const sim *const wb = O.world[B];
    int late = 0, worst = 0;
    O.in[A] = (sim_input){ .yaw = 1 }; O.in[B] = (sim_input){ .yaw = 2 };
    for (int n = 0; n < 24; n++) {
        /* she stands still: nothing but this one change is there to be sent */
        const int item = n % 3 == 0 ? item_of("torch") : n % 3 == 1 ? item_of("bow") : -1;
        S->players[pa].bag[0] = item < 0 ? (item_stack)EMPTY_STACK : stack_make(&C, item, 1, 50); S->players[pa].hotbar = 0;
        S->players[pa].worn[0] = n % 2 ? stack_make(&C, item_of("helmet_scrap"), 1, 50) : (item_stack)EMPTY_STACK;
        O.in[A].crouch = n % 4 < 2;
        int t = 0;
        for (; t < 3 * SIM_HZ; t++) {
            online_step(&O);
            const player *p = &wb->players[pa];
            if (p->used && (stack_empty(&p->bag[0]) ? -1 : p->bag[0].item) == item && stack_empty(&p->worn[0]) == !(n % 2) && p->crouching == (n % 4 < 2)) break;
        }
        late += t == 3 * SIM_HZ; worst = maxi(worst, t);
    }
    CHECK(!late, "%d of 24 changes never arrived", late);
    /* gone is told as surely */
    int gone = 0, back = 0;
    for (int n = 0; n < 6; n++) {
        put_player(S, pa, 900, 900);
        int t = 0;
        for (; t < 3 * SIM_HZ && client_shown(O.cl[B], NK_PLAYER, pa, 0); t++) online_step(&O);
        gone += t < 3 * SIM_HZ; worst = maxi(worst, t);
        put_player(S, pa, 204, 200);
        for (t = 0; t < 3 * SIM_HZ && !client_shown(O.cl[B], NK_PLAYER, pa, 0); t++) online_step(&O);
        back += t < 3 * SIM_HZ; worst = maxi(worst, t);
    }
    CHECK(gone == 6 && back == 6, "gone %d and back %d of 6", gone, back);
    printf("  30%% loss: a single change, leaving and coming back arrive after %.2f s at worst\n", (double)worst / SIM_HZ);
    stop();
}

/* --- the list, the server's card and the talk, as the menus get them --- */
static void test_talk(void) {
    start(40, 0, (server_config){ .note = "Be kind." });
    proto_chat line;
    const proto_info *info = client_info(O.cl[B]);
    CHECK(!strcmp(info->note, "Be kind.") && info->slots > 0 && info->rules.online && !info->rules.pvp && info->role == ROLE_PLAYER, "the card: \"%s\", %d places", info->note, info->slots);
    const proto_roster *ada = client_player(O.cl[B], pa), *bob = client_player(O.cl[B], pb);
    CHECK(ada && bob && !strcmp(ada->name, "Ada") && !strcmp(bob->name, "Bob") && !client_player(O.cl[B], 77), "the list");
    online_run(&O, 6 * SIM_HZ);
    CHECK(ada->ping_ms > 60 && ada->ping_ms < 140, "her round trip over 2 x 40 ms shows as %d ms", ada->ping_ms);
    while (client_chat_next(O.cl[A], &line) || client_chat_next(O.cl[B], &line)) {}
    CHECK(!client_say(O.cl[A], CHAT_ALL, "Wer hat mein \x07Öl?\n"), "said");
    online_run(&O, 30);
    CHECK(client_chat_next(O.cl[B], &line) && line.from == pa && line.kind == CHAT_ALL && !strcmp(line.text, "Wer hat mein Öl?"), "Bob hears her, without the bell: \"%s\"", line.text);
    CHECK(client_chat_next(O.cl[A], &line) && line.from == pa && !client_chat_next(O.cl[A], &line), "and she herself, once");
    /* no crews yet: a line to the crew comes back to the speaker alone */
    client_say(O.cl[A], CHAT_CREW, "psst");
    online_run(&O, 30);
    CHECK(client_chat_next(O.cl[A], &line) && line.kind == CHAT_CREW && !client_chat_next(O.cl[B], &line), "crew talk stays in the crew");
    /* a flood: some get through, for the rest she is told how long to wait, and Bob is not drowned */
    for (int i = 0; i < 40; i++) client_say(O.cl[A], CHAT_ALL, "buy gold");
    online_run(&O, 60);
    int heard = 0;
    while (client_chat_next(O.cl[B], &line)) heard += line.from == pa;
    while (client_chat_next(O.cl[A], &line)) {}
    const u32 wait = client_hushed(O.cl[A]);
    CHECK(heard >= 1 && heard < 12 && wait >= 1 && wait < 100 && !client_hushed(O.cl[A]) && !client_hushed(O.cl[B]), "of 40 lines Bob heard %d, Ada is to wait %.1f s", heard, (double)wait / 10);
    /* the console of the server is not hers */
    client_admin(O.cl[B], "give plasma_rifle 1");
    online_run(&O, 30);
    server_stats st;
    server_get_stats(O.sv, &st);
    CHECK(client_chat_next(O.cl[B], &line) && line.kind == CHAT_SERVER && st.admin == 0 && st.admin_refused == 1, "an admin line from a player: \"%s\"", line.text);
    server_notice(O.sv, NOBODY, "Restart in five minutes.");
    online_run(&O, 30);
    CHECK(client_chat_next(O.cl[A], &line) && client_chat_next(O.cl[B], &line) && line.kind == CHAT_SERVER && !strcmp(line.text, "Restart in five minutes."), "the server speaks");
    /* She goes: away at once, off the list when her body is (half a minute, people.c) */
    CHECK(info->stay == 30 && info->stay_fight == 300 && !client_player(O.cl[B], pa)->away, "how long a body stays: %d s, %d s after a fight", info->stay, info->stay_fight);
    online_drop(&O, A);
    online_run(&O, 60);
    CHECK(client_player(O.cl[B], pa) && client_player(O.cl[B], pa)->away && player_active(S, pa) && client_player(O.cl[B], pb), "who left stands there for a while");
    online_run(&O, 31 * SIM_HZ);
    CHECK(!client_player(O.cl[B], pa) && !player_active(S, pa) && client_player(O.cl[B], pb), "and then is off the list");
    stop();
}

/* --- coming into a world that others have built in for a long time --- */
static void test_big_join(void) {
    enum { PIECES = 30000, SIDE = 200 };
    sim *const world = world_flat(ON_SEED);
    const double t0 = now_ms();
    /* Sixteen people's work, a stripe each: one alone may not build that much, nor where people arrive. So it is put up
     * as an admin's hand would (trusted); whose it is, is told to who comes all the same */
    enum { OWNERS = 16 };
    crowd(world, OWNERS);
    static driver hands;
    u32 crew_[OWNERS];
    for (u32 w = 0; w < OWNERS; w++) crew_[w] = w;
    crew_up(world, &hands, "Sixteen", crew_, OWNERS);        /* wall to wall they are one base: of strangers it would all be the holder's */
    const vec3 home = world->players[0].body.pos;           /* where newcomers arrive */
    for (int w = 0; w < OWNERS; w++) world->players[w].cheats.noclip = world->players[w].cheats.build_free = 1;
    /* foundations with a wall on every third: two kinds of body, some with a neighbour to lean on */
    int built = 0;
    const int found = piece_of("foundation_wood"), wall_ = piece_of("wall_wood");
    for (int k = 0; k < SIDE * SIDE && built < PIECES; k++) {
        const vec3 at = ground_at(world, home.x + ((float)(k % SIDE) - SIDE / 2) * 3 + 1.5f, home.z + ((float)(k / SIDE) - SIDE / 2) * 3 + 1.5f);
        const u32 by = (u32)(k / SIDE * OWNERS / SIDE);
        world->players[by].body.pos = v3_add(at, v3(0.4f, 0, 0.4f));
        world->event_count = 0;
        build_command(world, by, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)found, .pos = v3_add(at, v3(0, 0.1f, 0)), .slots = NO_SLOTS, .trusted = 1 });
        const int ok = world->event_count && world->events[world->event_count - 1].kind == EV_PIECE_PLACED;
        built += ok;
        if (!ok || k % 3) continue;
        world->event_count = 0;
        build_command(world, by, &(sim_cmd){ .kind = CMD_BUILD, .a = (u32)wall_, .pos = v3_add(at, v3(0, 0.3f, -1.5f)), .slots = NO_SLOTS, .trusted = 1 });
        built += world->event_count && world->events[world->event_count - 1].kind == EV_PIECE_PLACED;
    }
    for (int w = 0; w < OWNERS; w++) { world->players[w].cheats.noclip = world->players[w].cheats.build_free = 0; put_player(world, (u32)w, home.x + (float)(w % 4), home.z + (float)(w / 4)); }
    world->event_count = 0;
    const double t1 = now_ms();
    CHECK(built == PIECES, "%d pieces stand", built);
    /* 20 Mbit/s, 30 ms each way; and a line a tenth as wide for comparison */
    static const struct { float rate; const char *name; double limit; } lines[] = { { 2.5e6f, "20 Mbit/s", 10 }, { 2.5e5f, "2 Mbit/s", 60 } };
    online_start(&O, world, 0, (server_config){ 0 });
    S = server_sim(O.sv);
    online_run(&O, 30);
    for (size_t l = 0; l < COUNT(lines); l++) {
        net_sim_link(O.net, &(net_link){ .delay_ms = 30, .jitter_ms = 3, .loss = 0.005f, .bandwidth = lines[l].rate });
        server_stats st;
        server_get_stats(O.sv, &st);
        const u64 from = O.ticks, bytes = st.thing_bytes;
        const int who = online_join(&O, 1, l ? "Bob" : "Ada");
        double work = 0;
        int settled = -1, playing = -1;
        for (int i = 0; i < 90 * SIM_HZ && settled < 0; i++) {
            const double w0 = now_ms();
            online_step(&O);
            work += now_ms() - w0;
            if (playing < 0 && client_state_of(O.cl[who]) == CL_PLAYING) playing = (int)(O.ticks - from);
            if (client_settled(O.cl[who])) settled = (int)(O.ticks - from);
            if (getenv("JOIN_TRACE") && i % 6 == 0 && playing >= 0) { host_stats hs; if (!host_get_stats(server_host(O.sv), server_conn(O.sv, client_me(O.cl[who])), &hs)) printf("    %3d cwnd %u flight %u queued %u rtt %.0f tx %.0f kB/s\n", i, hs.chan.cwnd, hs.chan.in_flight, hs.chan.queued[PS_BULK], (double)hs.chan.rtt_ms, (double)hs.tx_bytes_s / 1000); }
        }
        server_get_stats(O.sv, &st);
        const u32 me = client_me(O.cl[who]);
        const sim *const copy = O.world[who];
        int n = 0;
        for (int i = 0; i < copy->piece_top; i++) n += copy->pieces[i].used && copy->pieces[i].body != PHYS_NONE;
        CHECK(settled >= 0 && (double)settled / SIM_HZ < lines[l].limit, "into a world of %d pieces over %s: %.1f s", built, lines[l].name, (double)settled / SIM_HZ);
        CHECK(n >= built - (int)l, "%d of %d pieces stand in the copy, with their bodies", n, built);
        online_run(&O, 30);
        CHECK(!online_differs(S, copy, me, 5), "the copy of the newcomer");
        printf("  into a world of %d pieces over %s: playing after %.2f s, everything there after %.2f s; %.0f kB of things, %.0f ms of work for both sides\n", built, lines[l].name,
               (double)playing / SIM_HZ, (double)settled / SIM_HZ, (double)(st.thing_bytes - bytes) / 1000, work);
        /* and what happens next still arrives as news, not as a download */
        const u64 before = st.thing_bytes;
        piece_destroy(S, 7 + (u32)l, NOBODY);
        online_run(&O, 40);
        server_get_stats(O.sv, &st);
        CHECK(!copy->pieces[7 + l].used && st.thing_bytes - before < 200, "one piece less is %llu bytes", (unsigned long long)(st.thing_bytes - before));
    }
    online_end(&O);
    (void)t0; (void)t1;
    if (getenv("ONLINE_TIME")) printf("  (building the world took %.0f ms)\n", t1 - t0);
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_copies();
    test_own();
    test_chests(0);
    test_chests(0.05f);
    test_hidden();
    test_secrets();
    test_corrections();
    test_rewind();
    test_decoy();
    test_loss();
    test_talk();
    test_admin();
    test_big_join();
    if (g_fails) printf("%d failed\n", g_fails); else printf("online world ok\n");
    return g_fails != 0;
}
