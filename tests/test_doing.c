/* What players are seen doing (common/sim/doing.c): how it begins and ends, and that a chair or a bed gives nobody
 * anything but rest. */
#define link unistd_link              /* sim.h has a type of that name */
#include <unistd.h>
#undef link
#include "players_fixture.h"


static sim *S;
static driver D;
static vec3 at;                      /* the site, a clear place on flat ground */
static char SAVE[256];

static void run(int ticks) { for (int i = 0; i < ticks; i++) tick(S, &D); }
static void ask(u32 who, cmd_kind kind, u32 a) { order(&D, who, (sim_cmd){ .kind = kind, .a = a, .slots = NO_SLOTS }); tick(S, &D); }
static void stand(u32 who, float x, float z) { S->players[who].body.pos = v3_add(at, v3(x, 0.02f, z)); S->players[who].body.vel = v3(0, 0, 0); D.in[who] = (sim_input){ 0 }; }
static u32 put(const char *id, float x, float z, float yaw) {
    order(&D, 0, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = v3_add(at, v3(x, 0, z)), .yaw = yaw, .slots = NO_SLOTS });
    tick(S, &D);
    u32 i = NONE32;
    CHECK(saw(S, EV_PIECE_PLACED, 0, &i), "%s: %s", id, told(S, 0));
    return i;
}
static u32 wall(float x, float z, float half_x, float half_z, float low, float high) {
    static box kept[8]; static int n;                  /* the physics keeps the pointer */
    box *const b = &kept[n++ % 8];
    *b = (box){ v3(0, (low + high) / 2, 0), v3(half_x, (high - low) / 2, half_z) };
    return phys_add(S->phys, BODY_PROP, 0, v3_add(at, v3(x, 0, z)), 0, 1, b, 1);
}
static float off(u32 who, float x, float z) { return hypotf(S->players[who].body.pos.x - at.x - x, S->players[who].body.pos.z - at.z - z); }
static void begin(void) {
    S = world_flat(5);
    crowd(S, 3);
    memset(&D, 0, sizeof D);
    S->cheats.no_ai = S->cheats.no_weather = S->rules.pvp = 1;
    S->time = 0.5 * (double)DAY_SECONDS;
    at = clearing(S, 300, 300, 14);
    for (u32 w = 0; w < 3; w++) { stand(w, 3 + (float)w * 2, 5); memset(S->players[w].known, 1, (size_t)C.research_count); S->players[w].cheats.build_free = 1; }
    crew_up(S, &D, "Sitters", (const u32[]){ 0, 1, 2 }, 3);
    run(30);
}
static void end(void) { sim_destroy(S); S = 0; }

static void test_looks(void) {
    u8 key[32], other[32];
    memset(key, 7, 32); memcpy(other, key, 32); other[31] ^= 1;
    CHECK(sim_look_of(key) && sim_look_of(key) == sim_look_of(key) && sim_look_of(key) != sim_look_of(other));
    /* Any number is a look, and only the choices are kept */
    rng r = rng_seed(4);
    u32 used = 0;
    int kinds[LOOK_SHIRTS] = { 0 };
    for (int i = 0; i < 20000; i++) {
        const u32 any = rng_u32(&r);
        const look_parts p = look_of(any), q = look_of(look_make(p));
        CHECK(p.face < LOOK_FACES && p.skin < LOOK_SKINS && p.hair < LOOK_HAIRS && p.hair_tint < LOOK_HAIR_TINTS && p.eyes < LOOK_EYES && p.shirt < LOOK_SHIRTS);
        CHECK(!memcmp(&p, &q, sizeof p) && look_make(q) == look_make(p) && look_make(p) && look_make(p) <= LOOK_MAX, "%x", any);
        memcpy(key, &any, 4);
        const u32 look = sim_look_of(key);
        CHECK(look == look_make(look_of(look)));
        used |= look; kinds[look_of(look).shirt]++;
    }
    memset(key, 7, 32);
    CHECK(used <= LOOK_MAX);
    for (int i = 0; i < LOOK_SHIRTS; i++) CHECK(kinds[i] > 20000 / LOOK_SHIRTS / 2, "shirt %d: %d of 20000", i, kinds[i]);
    begin();
    CHECK(S->players[0].look && S->players[1].look && S->players[0].look != S->players[1].look && S->players[1].look != S->players[2].look, "without keys they differ as well");
    const int slot = sim_player_join(S, key, "Seven");
    CHECK(slot == 3 && S->players[3].look == sim_look_of(key));
    sim_player_leave(S, 3);
    S->players[3].look = 99;                                   /* an admin's doing */
    CHECK(sim_player_join(S, key, "Seven") == 3 && S->players[3].look == 99, "coming again changes nothing");
    person_key(&S->players[0], other);
    CHECK(S->players[0].look == sim_look_of(other), "the owner of a hosted world gets the look of their key");
    end();
    S = world_flat(5);
    CHECK(!S->players[0].look, "alone the client says who one is");
    end();
}

static void test_emotes(void) {
    begin();
    player *const p = &S->players[0];
    ask(0, CMD_EMOTE, EMOTE_COUNT);
    CHECK(!p->doing && refused_as(S, 0, REFUSE_INDEX));
    for (u32 e = 0; e < EMOTE_COUNT; e++) {
        if (emote_seconds[e] <= 0) continue;                   /* sitting, dancing and talking go on, see below */
        ask(0, CMD_EMOTE, e);
        const u64 since = p->doing_since;
        CHECK(p->doing == DOING_EMOTE && p->doing_arg == e && !player_rests(p));
        int n = 0;
        while (p->doing && n < 1000) { run(1); n++; }
        CHECK(p->doing == DOING_NONE && fabsf((float)(S->tick - since) / SIM_HZ - emote_seconds[e]) < 0.05f, "%s took %.2f s", emote_names[e], (double)(S->tick - since) / SIM_HZ);
    }
    for (u32 e = EMOTE_DANCE; e <= EMOTE_TALK; e += EMOTE_TALK - EMOTE_DANCE) {
        ask(0, CMD_EMOTE, e); run(20 * SIM_HZ);
        CHECK(p->doing == DOING_EMOTE && p->doing_arg == e && !player_rests(p), "%s goes on", emote_names[e]);
        D.in[0].move_z = 1; run(3); D.in[0] = (sim_input){ 0 }; run(60);
        CHECK(!p->doing, "%s ends with a step", emote_names[e]);
    }
    /* What ends one */
    #define ENDS(what) do { ask(0, CMD_EMOTE, EMOTE_CLAP); CHECK(p->doing == DOING_EMOTE); what; CHECK(p->doing != DOING_EMOTE, "%s", #what); D.in[0] = (sim_input){ 0 }; run(60); } while (0)
    ENDS(D.in[0].move_z = -1; run(2));
    ENDS(D.in[0].jump = 1; run(2));
    ENDS(D.in[0].attack = 1; run(2));
    ENDS(player_hurt(S, 0, 1, at, HARM_NONE); run(2));
    ENDS(ask(0, CMD_SELECT_HOTBAR, 2));
    ask(0, CMD_EMOTE, EMOTE_CLAP); ask(0, CMD_EMOTE, EMOTE_WAVE);
    CHECK(p->doing_arg == EMOTE_WAVE, "one after the other");
    /* Not in the air, in the water, asleep or dead */
    run(200);
    p->body.pos.y += 3; run(2); ask(0, CMD_EMOTE, EMOTE_WAVE); CHECK(!p->doing, "in the air"); run(120);
    p->in_water = 1; player_emote(S, 0, EMOTE_WAVE); CHECK(!p->doing, "swimming"); p->in_water = 0;
    p->life.sleeping = 1; player_emote(S, 0, EMOTE_WAVE); CHECK(p->doing != DOING_EMOTE, "asleep"); p->life.sleeping = 0; run(3); CHECK(!p->doing);
    /* Sitting on the ground lasts, holds the body and leaves the hands free */
    const vec3 here = p->body.pos;
    ask(0, CMD_EMOTE, EMOTE_SIT);
    ask(0, CMD_SELECT_HOTBAR, 1);
    run(1200);
    CHECK(p->doing == DOING_EMOTE && p->doing_arg == EMOTE_SIT && player_rests(p) && v3_dist(here, p->body.pos) < 0.05f);
    D.in[0].move_x = 1; run(20);
    CHECK(!p->doing && v3_dist(here, p->body.pos) > 0.1f);
    D.in[0] = (sim_input){ 0 };
    ask(0, CMD_EMOTE, EMOTE_WAVE);
    p->life.health = 1; player_hurt(S, 0, 50, at, HARM_NONE);
    CHECK(p->life.dead && !p->doing);
    ask(0, CMD_EMOTE, EMOTE_WAVE);
    CHECK(!p->doing);
    end();
}

static void test_chair(void) {
    begin();
    player *const p = &S->players[0];
    const u32 chair = put("chair", 0, 0, 0.5f);
    stand(0, 0.4f, 1.2f); run(5);
    const vec3 stood = p->body.pos;
    ask(0, CMD_USE_PIECE, chair);
    CHECK(p->doing == DOING_SIT && p->seat == chair + 1 && off(0, 0, 0) < 0.01f && fabsf(remainderf(p->seat_yaw - 0.5f - PI_F, 2 * PI_F)) < 0.01f, "sits, with the back to the back");
    D.in[0].yaw = 2; run(300);
    CHECK(p->doing == DOING_SIT && off(0, 0, 0) < 0.01f && fabsf(remainderf(p->seat_yaw - 0.5f - PI_F, 2 * PI_F)) < 0.01f && p->yaw == 2, "looks about without turning the body");
    /* One each */
    stand(1, -1.2f, 0); run(5);
    ask(1, CMD_USE_PIECE, chair);
    CHECK(!S->players[1].doing && off(1, -1.2f, 0) < 0.1f && !strcmp(told(S, 1), "Somebody sits there"));
    /* Up again: where he stood, and not down again at once */
    D.in[0].move_z = -1; run(1); D.in[0] = (sim_input){ 0 };
    CHECK(!p->doing && !p->seat && v3_dist(p->body.pos, stood) < 0.15f, "%.2f m from where he stood", (double)v3_dist(p->body.pos, stood));
    ask(0, CMD_USE_PIECE, chair);
    CHECK(!p->doing, "no jumping to and fro");
    run(SIM_HZ * 2);
    ask(1, CMD_USE_PIECE, chair);
    CHECK(S->players[1].doing == DOING_SIT, "free for the next");
    ask(1, CMD_USE_PIECE, chair);
    CHECK(!S->players[1].doing, "the same key gets up");
    /* Too far, though in reach of the hand */
    stand(0, 0, 2.5f); run(5);
    ask(0, CMD_USE_PIECE, chair);
    CHECK(!p->doing && off(0, 0, 2.5f) < 0.1f);
    /* Being hit: at full strength, he gets up, and counts it */
    stand(0, 0, 1.2f); run(5);
    ask(0, CMD_USE_PIECE, chair);
    const float health = p->life.health; const u8 hits = p->hits;
    player_hurt(S, 0, 10, v3_add(p->body.pos, look_dir(p->seat_yaw, 0)), HARM_NONE);
    CHECK(p->life.health <= health - 9.9f && p->hits == (u8)(hits + 1) && p->hit_from == 0 && p->doing == DOING_SIT, "written down, not moved within the shot");
    run(1);
    CHECK(!p->doing && off(0, 0, 1.2f) < 0.1f);
    /* The four sides */
    p->yaw = 0;
    static const vec3 sides[4] = { { 0, 0, -3 }, { 3, 0, 0 }, { 0, 0, 3 }, { -3, 0, 0 } };
    for (int k = 0; k < 4; k++) { player_hurt(S, 0, 0.1f, v3_add(p->body.pos, sides[k]), HARM_NONE); CHECK(p->hit_from == k, "side %d came as %d", k, p->hit_from); }
    /* The chair is taken away */
    run(SIM_HZ * 2);
    ask(0, CMD_USE_PIECE, chair);
    CHECK(p->doing == DOING_SIT);
    ask(1, CMD_REMOVE_PIECE, chair);
    run(2);
    CHECK(!S->pieces[chair].used && !p->doing && off(0, 0, 1.2f) < 0.1f);
    /* Leaving frees it, dying as well */
    const u32 next = put("chair", 0, 0, 0);
    run(SIM_HZ * 2);
    stand(2, 0, 1.2f); run(5);
    ask(2, CMD_USE_PIECE, next);
    CHECK(S->players[2].doing == DOING_SIT);
    sim_player_leave(S, 2);
    CHECK(!S->players[2].doing && off(2, 0, 1.2f) < 0.1f);
    ask(0, CMD_USE_PIECE, next);
    CHECK(p->doing == DOING_SIT);
    p->life.health = 1; player_hurt(S, 0, 50, at, HARM_NONE); run(2);
    CHECK(p->life.dead && !p->doing && !p->seat);
    end();
}

/* Nobody gets anywhere by sitting down */
static void test_no_way_through(void) {
    begin();
    player *const p = &S->players[0];
    const u32 chair = put("chair", 0, 0, 0), bed = put("bed", 0, 6, 0);
    static const struct { const char *what; float low, high; } in_between[] = { { "a wall", 0, 2.5f }, { "a window: only the breast wall", 0, 0.9f }, { "bars over the head", 1.3f, 2.5f } };
    for (size_t k = 0; k < COUNT(in_between); k++) {
        const u32 w = wall(0, 0.6f, 2, 0.05f, in_between[k].low, in_between[k].high);
        stand(0, 0, 1.3f); run(3);
        player_sit(S, 0, chair);
        CHECK(!p->doing && off(0, 0, 1.3f) < 0.1f, "through %s", in_between[k].what);
        phys_remove(S->phys, w);
    }
    /* A wall goes up behind him where he stood: he must not come out on its far side */
    stand(0, 0, 1.5f); run(3);
    player_sit(S, 0, chair);
    CHECK(p->doing == DOING_SIT);
    const u32 w = wall(0, 0.8f, 3, 0.1f, 0, 2.5f);
    D.in[0].move_x = 1; run(1); D.in[0] = (sim_input){ 0 };
    CHECK(!p->doing && p->body.pos.z < at.z + 0.7f, "came out at %.2f", (double)(p->body.pos.z - at.z));
    phys_remove(S->phys, w);
    /* Asleep behind a wall from the bed: on the spot, not in the bed */
    run(SIM_HZ * 2);
    p->bed_piece = bed;
    const u32 w2 = wall(1.2f, 6, 0.05f, 3, 0, 2.5f);
    stand(0, 2, 6); run(3);
    p->life.sleeping = 1; run(1);
    CHECK(p->doing == DOING_LIE && !p->doing_arg && !p->seat && off(0, 2, 6) < 0.1f);
    p->life.sleeping = 0; run(1);
    CHECK(!p->doing);
    phys_remove(S->phys, w2);
    /* From as far off as a bed is used, with nothing in between: into it */
    run(SIM_HZ * 2);
    stand(0, 4.5f, 6); run(3);
    p->life.sleeping = 1; run(1);
    CHECK(p->doing == DOING_LIE && p->doing_arg == 1 && p->seat == bed + 1, "from 4.5 m: doing %d %d", p->doing, p->doing_arg);
    p->life.sleeping = 0; run(1);
    CHECK(!p->doing && off(0, 4.5f, 6) < 0.15f, "back where he stood");
    end();
}

/* A line of fire at every height: whoever sits or lies is hit where he is seen, and never less than before */
static int struck(u32 who, vec3 from, vec3 to) {
    player *const p = &S->players[who], *const by = &S->players[2];                /* no friend of theirs */
    const float before = p->life.health;
    by->body.pos = v3_sub(from, v3(0, 1.65f, 0)); by->body.vel = v3(0, 0, 0);
    const vec3 d = v3_norm(v3_sub(to, from));
    D.in[2] = (sim_input){ .yaw = atan2f(-d.x, -d.z), .pitch = asinf(d.y) };
    by->yaw = D.in[2].yaw; by->pitch = D.in[2].pitch;
    by->bag[0] = stack_make(&C, item_of("laser_pistol"), 1, 50);
    by->bag[0].charge = 5; by->bag[0].durability = 100; by->hotbar = 0; by->swing = by->reload = 0; by->crouching = 0; by->recoil_pitch = by->recoil_yaw = 0;
    D.in[2].attack = D.in[2].aim = 1;
    weapon_tick(S, 2, &D.in[2]);
    D.in[2] = (sim_input){ 0 };
    const int hit = p->life.health < before;
    p->life.health = 100; p->life.dead = 0;
    return hit;
}
static void test_can_be_hit(void) {
    begin();
    S->people[S->players[2].person].crew = 0;
    player *const p = &S->players[0];
    const u32 chair = put("chair", 0, 0, PI_F), bed = put("bed", 0, 6, 0);
    stand(0, 0, -1.2f); run(3);
    player_sit(S, 0, chair);
    CHECK(p->doing == DOING_SIT);
    CHECK(struck(0, v3_add(at, v3(0, 1.2f, -5)), v3_add(at, v3(0, 1.15f, 0))) && struck(0, v3_add(at, v3(0, 1.2f, -5)), v3_add(at, v3(0, 1.6f, 0))), "sitting: breast, and as high as if he stood");
    /* A blast on the far side of the chair: its back is no cover */
    const float before = p->life.health;
    explosion(S, v3_add(at, v3(0, 0.45f, 1.5f)), 4, 40, 2);
    CHECK(p->life.health < before - 3, "the blast took %.1f", (double)(before - p->life.health));
    p->life.health = 100;
    run(2); run(SIM_HZ * 2);
    /* In bed: feet, middle and head */
    p->bed_piece = bed;
    stand(0, 1.3f, 6); run(3);
    const vec3 stood = p->body.pos;
    p->life.sleeping = 1; run(1);
    CHECK(p->doing == DOING_LIE && p->doing_arg == 1 && p->seat == bed + 1 && off(0, 0, 6) < 0.05f && p->body.pos.y > at.y + 0.3f, "%.2f up, doing %d %d, seat %u, pause %d, sleeping %d", (double)(p->body.pos.y - at.y), p->doing, p->doing_arg, p->seat, (int)(i64)(p->seat_pause - S->tick), p->life.sleeping);
    for (int k = -1; k <= 1; k++) CHECK(struck(0, v3_add(at, v3(3, 2.2f, 6 + 0.65f * (float)k)), v3_add(p->body.pos, v3(0, 0.25f, 0.65f * (float)k))), "in bed, %d", k);
    p->life.sleeping = 1; run(1);
    ask(0, CMD_SELECT_HOTBAR, 1);                            /* any deed wakes */
    CHECK(!p->life.sleeping && !p->doing && v3_dist(p->body.pos, stood) < 0.15f, "beside the bed, %.2f m off", (double)v3_dist(p->body.pos, stood));
    end();
}

static void test_small_things(void) {
    begin();
    player *const p = &S->players[0];
    p->life.food = 50;
    p->bag[3] = EMPTY_STACK;
    int food = -1, drink = -1;
    for (int i = 0; i < C.item_count; i++) if (C.items[i].kind == ITEM_CONSUMABLE) { if (food < 0 && C.items[i].food > 0 && C.items[i].drink <= 0) food = i; if (drink < 0 && C.items[i].drink > 0 && C.items[i].food <= 0) drink = i; }
    CHECK(food >= 0 && drink >= 0);
    p->life.water = 50;
    p->bag[3] = stack_make(&C, food, 2, 50); p->bag[4] = stack_make(&C, drink, 1, 50);
    ask(0, CMD_USE_ITEM, 3);
    CHECK(p->doing == DOING_EAT);
    D.in[0].move_z = -1; run(30);
    CHECK(p->doing == DOING_EAT && p->body.vel.z < -1, "eating holds nobody up");
    D.in[0] = (sim_input){ 0 };
    run((int)(doing_seconds[DOING_EAT] * SIM_HZ) - 28);
    CHECK(!p->doing);
    ask(0, CMD_USE_ITEM, 4);
    CHECK(p->doing == DOING_DRINK);
    run(120);
    ask(0, CMD_DROP_STACK, 3);
    run(60);
    for (int i = 0; i < MAX_DROPS; i++) if (S->drops[i].used) S->drops[i].pos = v3_add(p->body.pos, v3(0.3f, 0.1f, 0.3f));
    ask(0, CMD_INTERACT, 0);
    CHECK(p->doing == DOING_PICKUP && saw(S, EV_PICKUP, 0, 0));
    run(60);
    CHECK(!p->doing);
    p->bag[0] = stack_make(&C, item_of("pistol"), 1, 50); p->hotbar = 0; p->bag[0].charge = 0;
    player_give(S, 0, stack_make(&C, C.items[item_of("pistol")].ammo, 20, 50));
    run(60);
    ask(0, CMD_RELOAD, 0);
    CHECK(p->doing == DOING_RELOAD && p->reload > 0);
    int n = 0;
    while (p->reload > 0 && n++ < 1000) run(1);
    run(1);
    CHECK(!p->doing && n > 20, "over when the magazine is in");
    /* At a chest: for as long as it is open */
    const u32 chest = put("chest_wood", 0, 0, 0), chair = put("chair", 2, 0, 0);
    stand(0, 0, 1.4f); run(5);
    ask(0, CMD_USE_PIECE, chest); run(2);
    CHECK(p->open_container != NONE32 && p->doing == DOING_WORK);
    run(300);
    CHECK(p->doing == DOING_WORK);
    ask(0, CMD_CLOSE, 0); run(1);
    CHECK(!p->doing);
    /* Who sits eats sitting */
    stand(0, 2, 1.2f); run(5);
    ask(0, CMD_USE_PIECE, chair);
    p->bag[3] = stack_make(&C, food, 2, 50);
    p->life.food = 50;
    ask(0, CMD_USE_ITEM, 3);
    CHECK(p->doing == DOING_SIT && p->bag[3].count == 1);
    /* Saved sitting, loaded sitting, and up again to the same place */
    const vec3 stood = p->stood;
    const u64 as = sim_hash(S);
    char error[128] = "";
    CHECK(sim_save(S, SAVE) == 0 && sim_load(S, SAVE, error, sizeof error) == 0 && sim_hash(S) == as, "%s", error);
    for (int i = 0; i <= 3; i++) { char path[300]; snprintf(path, sizeof path, i ? "%s.%d" : "%s", SAVE, i); unlink(path); }
    CHECK(S->players[0].doing == DOING_SIT && S->players[0].seat == chair + 1);
    D.in[0].jump = 1; run(1);
    CHECK(!S->players[0].doing && v3_dist(S->players[0].body.pos, stood) < 0.2f);
    end();
}

/* --- the first minutes --- */
static u32 lone_node(const char *id) {                 /* one with nothing else to take around it */
    const int type = content_find_node(&C, id);
    const world_layout *const w = S->layout;
    for (int i = 0; i < w->node_count; i++) {
        if (w->nodes[i].type != type || S->nodes[i].gone) continue;
        int alone = 1;
        for (int k = 0; k < w->node_count && alone; k++) alone = k == i || hypotf(w->nodes[k].pos.x - w->nodes[i].pos.x, w->nodes[k].pos.z - w->nodes[i].pos.z) > 5;
        for (int k = 0; k < w->prop_count && alone; k++) alone = hypotf(w->props[k].pos.x - w->nodes[i].pos.x, w->props[k].pos.z - w->nodes[i].pos.z) > 25;
        if (alone) return (u32)i;
    }
    CHECK(0, "no %s stands alone", id);
    return 0;
}
static int count_of(u32 who, const char *id) { return slots_count(S->players[who].bag, BAG_SLOTS, item_of(id)); }
static void look_past(u32 who, vec3 target, float side) {           /* `side` metres to the right of it */
    const vec3 to = v3_sub(target, player_eye(S, who));
    const float far_ = hypotf(to.x, to.z);
    D.in[who].yaw = atan2f(-(to.x - to.z / far_ * side), -(to.z + to.x / far_ * side));
    D.in[who].pitch = atan2f(to.y, far_);
    run(2);
}
static void test_first_minutes(void) {
    begin();
    player *const p = &S->players[0];
    /* Empty hands, the torch is there to be taken */
    sim *fresh = world_flat(6);
    CHECK(stack_empty(&fresh->players[0].bag[fresh->players[0].hotbar]) && fresh->players[0].bag[0].item == item_of("torch"));
    sim_destroy(fresh);
    /* A pile is taken without hitting it exactly, but not from anywhere */
    const u32 pile = lone_node("stick_pile");
    at = S->layout->nodes[pile].pos;
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    stand(1, 60, 60); stand(2, 62, 60);
    stand(0, 0, 2.2f); run(5);
    static const struct { float side; int hit; } aims[] = { { 0, 1 }, { 0.6f, 1 }, { -0.6f, 1 }, { 1.6f, 0 } };
    for (int k = 0; k < (int)COUNT(aims); k++) {
        look_past(0, at, aims[k].side);
        CHECK((p->target.kind == BODY_NODE && p->target.index == pile) == aims[k].hit, "%.1f m beside it: kind %d", (double)aims[k].side, p->target.kind);
    }
    stand(0, 0, 3.4f); run(5); look_past(0, at, 0);
    CHECK(p->target.kind != BODY_NODE, "out of reach");
    /* Behind a wall it stays */
    stand(0, 0, 2.2f); run(5);
    const u32 between = wall(0, 1.2f, 2, 0.1f, 0, 1.2f);
    look_past(0, at, 0.5f);
    CHECK(p->target.kind != BODY_NODE, "through a wall");
    phys_remove(S->phys, between);
    /* Standing on it and looking ahead will do */
    stand(0, 0.2f, 0.2f); run(5);
    D.in[0].pitch = 0; run(2);
    CHECK(p->target.kind == BODY_NODE && p->target.index == pile, "at the feet");
    ask(0, CMD_INTERACT, 0);
    CHECK(count_of(0, "stick") == 3 && S->nodes[pile].gone);
    /* The dead do not reach for anything */
    const u32 stones = lone_node("stone_small");
    at = S->layout->nodes[stones].pos;
    stand(0, 0, 1.5f); run(5); look_past(0, at, 0.5f);
    CHECK(p->target.index == stones);
    /* What is built over is gone, also from an older file that did not know of it */
    put("foundation_wood", 0, 0, 0);
    CHECK(S->nodes[stones].gone);
    S->nodes[stones].gone = 0; S->nodes[stones].hp = 1; S->nodes[stones].respawn = 0;
    char error[128] = "";
    CHECK(sim_save(S, SAVE) == 0 && sim_load(S, SAVE, error, sizeof error) == 0 && !S->nodes[stones].gone, "%s", error);
    run(1);
    CHECK(S->nodes[stones].gone);
    for (int i = 0; i <= 3; i++) { char path[300]; snprintf(path, sizeof path, i ? "%s.%d" : "%s", SAVE, i); unlink(path); }
    /* A dead tree gives sticks to bare hands, one at a time and not without end */
    const u32 tree = lone_node("tree_dead_a");
    at = S->layout->nodes[tree].pos;
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    p->hotbar = HOTBAR - 1;
    stand(0, 0, 1.6f); run(60); look_past(0, v3_add(at, v3(0, 1.4f, 0)), 0);
    CHECK(p->target.kind == BODY_NODE && p->target.index == tree);
    for (int i = 0; i < 10; i++) ask(0, CMD_INTERACT, 0);
    CHECK(count_of(0, "stick") == 1, "%d for ten keys in ten ticks", count_of(0, "stick"));
    const float full = S->nodes[tree].hp + 1;
    for (int i = 0; i < 30 * 60; i++) if (i % 60 == 0) ask(0, CMD_INTERACT, 0); else run(1);
    CHECK(count_of(0, "stick") == (int)(full * 0.5f) && !S->nodes[tree].gone && !node_branches(S, tree), "%d sticks from a tree of %.1f", count_of(0, "stick"), (double)full);
    end();
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    (void)now_ms; (void)put_player;
    snprintf(SAVE, sizeof SAVE, "%s/asm-surv-test-doing-%d.sav", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    test_looks();
    test_emotes();
    test_chair();
    test_no_way_through();
    test_can_be_hit();
    test_small_things();
    test_first_minutes();
    printf("doing: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
