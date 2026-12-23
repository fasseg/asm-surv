/* The first days: where one wakes up, what a hut keeps off, whether the first night can be slept through, what a
 * misplaced piece gives back. Real content on flat ground. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "players_fixture.h"

static driver D;
static sim *world(void) {
    sim *s = world_flat(5);
    D = (driver){ .r = rng_seed(1) };
    s->layout->node_count = s->layout->loot_count = 0;
    s->cheats.no_weather = 1;
    weather_force(&s->weather, WEATHER_CLEAR, 1e6f);
    s->tick = 3600 * SIM_HZ;                                 /* no newcomer any more, whom the weather spares */
    return s;
}
static u32 corpse_of(const sim *s, u32 i) { for (u32 k = 0; k < (u32)s->container_top; k++) if (s->containers[k].used && s->containers[k].kind == 2 && s->containers[k].owner == i) return k; return NONE32; }
static float flat(vec3 a, vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static u32 put(sim *s, const char *id, vec3 pos, float yaw) {
    player *const p = &s->players[0];
    const player_cheats was = p->cheats;
    p->cheats.build_free = p->cheats.noclip = 1;
    p->body.pos = v3_add(pos, v3(0.5f, 1, 1)); p->body.vel = v3(0, 0, 0);
    order(&D, 0, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .yaw = yaw, .slots = NO_SLOTS });
    tick(s, &D);
    p->cheats = was;
    u32 index = NONE32;
    CHECK(saw(s, EV_PIECE_PLACED, 0, &index), "%s: %s", id, told(s, 0));
    return index;
}
/* One square with walls on so many sides; the fourth is a doorway with its door. Returns the floor */
static vec3 hut(sim *s, vec3 at, int sides, int roof) {
    const vec3 o = v3_add(ground_at(s, at.x, at.z), v3(0, 0.3f, 0));
    put(s, "foundation_wood", o, 0);
    if (sides > 0) put(s, "wall_wood", v3_add(o, v3(0, 0, -1.5f)), PI_F);
    if (sides > 1) put(s, "wall_wood", v3_add(o, v3(0, 0, 1.5f)), 0);                   /* the first two face each other */
    if (sides > 2) put(s, "wall_wood", v3_add(o, v3(-1.5f, 0, 0)), -PI_F / 2);
    if (sides > 3) { put(s, "doorway_wood", v3_add(o, v3(1.5f, 0, 0)), PI_F / 2); put(s, "door_wood", v3_add(o, v3(1.5f, 0, 0)), PI_F / 2); }
    if (roof && sides < 2) { put(s, "wall_wood", v3_add(o, v3(0, 0, 1.5f)), 0); }
    if (roof) put(s, "floor_wood", v3_add(o, v3(0, 3, 0)), 0);
    return o;
}
static void stand(sim *s, vec3 at) { s->players[0].body.pos = v3_add(at, v3(0, 0.05f, 0)); s->players[0].body.vel = v3(0, 0, 0); }
static void idle(sim *s, int ticks) { for (int i = 0; i < ticks; i++) tick(s, &D); }
static u32 beast(sim *s, const char *id, vec3 at, creature_mode mode) {
    const int i = creature_spawn(s, creature_of(id), at, 0);
    CHECK(i >= 0);
    s->creatures[i].mode = (u8)mode;
    return (u32)i;
}

/* --- waking up --- */

static void die_and_wake(sim *s) {
    player_damage(s, 0, 1000, DMG_BLUNT, s->players[0].body.pos, NOBODY, HARM_NONE, 0);
    CHECK(s->players[0].life.dead);
    s->event_count = 0;
    player_respawn(s, 0);
    CHECK(!s->players[0].life.dead);
}
static void test_waking(void) {
    sim *s = world();
    s->cheats.no_ai = 1;
    const vec3 camp = s->layout->pois[0].pos, away = v3(camp.x + 300, 0, camp.z + 40);
    const vec3 o = hut(s, away, 4, 1);
    const u32 bed = put(s, "bed_roll", o, 0);
    stand(s, v3_add(o, v3(0.9f, 0, 0.6f)));
    s->time = 0.2 * DAY_SECONDS;
    build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .trusted = 1, .a = bed });
    CHECK(s->players[0].bed_piece == bed, "%s", told(s, 0));
    /* Quiet: in bed */
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, o) < 1);
    /* Something hunts there, or a wolf stands next to it: at the camp, and the bed stays theirs */
    for (int hunts = 0; hunts < 2; hunts++) {
        const u32 wolf = beast(s, "wolf", v3_add(o, v3(hunts ? 35 : 20, 0, 0)), hunts ? CM_CHASE : CM_WANDER);
        die_and_wake(s);
        CHECK(flat(s->players[0].body.pos, camp) < 40 && s->players[0].bed_piece == bed && flat(s->players[0].spawn, o) < 1);
        CHECK(!strcmp(told(s, 0), "Your bed is under attack. You wake up at the old camp"), "%s", told(s, 0));
        s->creatures[wolf].used = 0;
    }
    /* A deer does not count */
    const u32 deer = beast(s, "deer", v3_add(o, v3(10, 0, 0)), CM_WANDER);
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, o) < 1);
    s->creatures[deer].used = 0;
    /* Raiders are only announced: in bed. They are at it: at the camp */
    s->bases[0].used = 1; s->bases[0].raid = RAID_WARNING; s->bases[0].pos = o;
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, o) < 1);
    s->bases[0].raid = RAID_FIRST_WAVE;
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, camp) < 40);
    /* The base stands at the camp itself: a quiet spot not far from it */
    s->bases[0].pos = camp;
    s->players[0].bed_piece = NONE32; s->players[0].spawn = camp;
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, camp) >= 100 && flat(s->players[0].body.pos, camp) < 230, "%.0f m", (double)flat(s->players[0].body.pos, camp));
    s->bases[0].raid = RAID_NONE;
    /* Broken by raiders or taken away: the camp, and they hear of it */
    s->players[0].bed_piece = bed; s->players[0].spawn = o;
    s->event_count = 0;
    piece_damage(s, bed, 1e6f, DMG_BLUNT, NOBODY);
    CHECK(s->players[0].bed_piece == NONE32 && flat(s->players[0].spawn, camp) < 40);
    CHECK(!strcmp(told(s, 0), "Your bed is gone. You will wake up at the old camp"), "%s", told(s, 0));
    die_and_wake(s);
    CHECK(flat(s->players[0].body.pos, camp) < 40);
    /* A world saved while the place of the bed was still kept */
    s->players[0].spawn = o;
    char error[128] = "";
    const char *const path = "build/newcomer.sav";
    CHECK(sim_save(s, path) == 0);
    CHECK(sim_load(s, path, error, sizeof error) == 0, "%s", error);
    CHECK(flat(s->players[0].spawn, camp) < 40);
    remove(path);
    sim_destroy(s);
}

/* --- shelter --- */

static void test_shelter(void) {
    /* Sides closed, whether that is shelter in the middle, and beside the open side */
    static const struct { int sides, roof, middle, edge; } huts[] = { { 4, 1, 1, 1 }, { 3, 1, 1, 0 }, { 2, 1, 0, 0 }, { 1, 1, 0, 0 }, { 4, 0, 0, 0 } };
    for (size_t i = 0; i < COUNT(huts); i++) {
        sim *s = world();
        const vec3 o = hut(s, v3(300, 0, 300), huts[i].sides, huts[i].roof);
        for (int edge = 0; edge < 2; edge++) {
            stand(s, v3_add(o, v3(edge ? 1.3f : 0, 0, 0)));
            idle(s, 20);
            CHECK(s->players[0].life.sheltered == (edge ? huts[i].edge : huts[i].middle), "%d sides, roof %d, %s: %d", huts[i].sides, huts[i].roof, edge ? "at the open side" : "in the middle", s->players[0].life.sheltered);
        }
        stand(s, v3_add(o, v3(8, -0.3f, 0)));
        idle(s, 1);
        CHECK(!s->players[0].life.sheltered);
        sim_destroy(s);
    }
}

/* --- the night --- */

enum { FIELD, FIELD_FIRE, ROOM, ROOM_FIRE };
typedef struct slept { float hours, coldest, health; const char *said; } slept;
/* From nine in the evening of the first day until they wake, with nothing on */
static slept night(biome where, int place) {
    static char said[64];
    sim *s = world();
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = (u8)where;
    s->layout->poi_count = 0;
    s->cheats.no_ai = 1;
    const vec3 o = place >= ROOM ? hut(s, v3(300, 0, 300), 4, 1) : ground_at(s, 300, 300);
    const u32 bed = put(s, "bed_roll", v3_add(o, v3(-0.7f, 0, 0)), 0), fire = place == FIELD_FIRE || place == ROOM_FIRE ? put(s, "campfire", v3_add(o, v3(0.9f, 0, -0.8f)), 0) : NONE32;
    for (int i = 0; i < 9; i++) player_give(s, 0, stack_make(&C, item_of("log"), 5, 50));
    if (fire != NONE32) {
        s->containers[s->devices[s->pieces[fire].device].container].slot[0] = stack_make(&C, item_of("log"), 50, 50);
        s->devices[s->pieces[fire].device].active = 1;
        s->pieces[fire].on = 1;
        for (int i = 0; i < 30 * SIM_HZ; i++) tick(s, &D);
    }
    s->players[0].life = (survival){ .health = 90, .stamina = 100, .food = 90, .water = 90, .body_temp = 36.2f };
    stand(s, v3_add(o, v3(0.2f, 0, 0.7f)));
    s->time = 0;
    while (day_fraction(s->time) < 0.875f || day_fraction(s->time) > 0.88f) s->time += 5;
    build_command(s, 0, &(sim_cmd){ .kind = CMD_USE_PIECE, .trusted = 1, .a = bed });
    s->event_count = 0;
    player_command(s, 0, &(sim_cmd){ .kind = CMD_SLEEP });
    slept n = { .coldest = 37, .said = said };
    snprintf(said, sizeof said, "%s", told(s, 0));
    const double from = s->time;
    while (s->players[0].life.sleeping && s->time - from < DAY_SECONDS) {
        if (fire != NONE32) s->containers[s->devices[s->pieces[fire].device].container].slot[0] = stack_make(&C, item_of("log"), 50, 50);
        tick(s, &D);
        n.coldest = minf(n.coldest, s->players[0].life.body_temp);
        if (told(s, 0)[0]) snprintf(said, sizeof said, "%s", told(s, 0));
    }
    n.hours = (float)((s->time - from) / DAY_SECONDS * 24);
    n.health = s->players[0].life.health;
    sim_destroy(s);
    return n;
}
static void test_night(void) {
    static const struct { const char *name; biome b; } places[] = { { "coast", BIOME_COAST }, { "forest", BIOME_FOREST }, { "marsh", BIOME_MARSH }, { "desert", BIOME_DESERT } };
    for (size_t i = 0; i < COUNT(places); i++) for (int fire = 0; fire < 2; fire++) {
        const slept n = night(places[i].b, fire ? ROOM_FIRE : ROOM);
        printf("  first night, %-6s, closed hut%s: %4.1f h asleep, body at least %.1f, health %.0f, \"%s\"\n", places[i].name, fire ? " with a fire" : "", (double)n.hours, (double)n.coldest, (double)n.health, n.said);
        CHECK(n.hours > 9 && !strcmp(n.said, "Good morning") && n.health >= 90);
        CHECK(n.coldest > 35.5f);
    }
    /* Not under the open sky in the forest, and they hear what would help. That does help */
    const slept field = night(BIOME_FOREST, FIELD);
    CHECK(field.hours <= 0 && !strcmp(field.said, "Too cold to sleep here. A fire nearby or a closed room would do"), "%.1f h: %s", (double)field.hours, field.said);
    const slept warm = night(BIOME_FOREST, FIELD_FIRE);
    CHECK(warm.hours > 9, "%.1f h: %s", (double)warm.hours, warm.said);
    /* In the mountains the hut is not enough */
    const slept high = night(BIOME_HIGHLAND, ROOM);
    CHECK(high.hours <= 0 && !strcmp(high.said, "Too cold to sleep here. A fire nearby would do"), "%.1f h: %s", (double)high.hours, high.said);
    const slept hearth = night(BIOME_HIGHLAND, ROOM_FIRE);
    CHECK(hearth.hours > 9, "%.1f h: %s", (double)hearth.hours, hearth.said);
}

/* --- taking back --- */

static long parts(const sim *s, const piece_def *d, int k) {
    static long n[MAX_ITEMS];
    count_items(s, n);
    return n[d->cost[k].item];
}
/* What comes back of each part of the cost after so many seconds, with so much of its health */
static void taken(const char *id, float seconds, float health, float share, int least) {
    sim *s = world();
    s->cheats.no_ai = 1;
    const piece_def *const d = &C.pieces[piece_of(id)];
    player *const p = &s->players[0];
    memset(p->known, 1, (size_t)C.research_count);
    for (int k = 0; k < d->cost_count; k++) player_give(s, 0, stack_make(&C, d->cost[k].item, d->cost[k].count, 50));
    long before[8];
    for (int k = 0; k < d->cost_count; k++) before[k] = parts(s, d, k);
    const vec3 at = ground_at(s, 300, 300);
    put_player(s, 0, 303, 300);
    order(&D, 0, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(id), .pos = at, .slots = NO_SLOTS });
    tick(s, &D);
    u32 index = NONE32;
    CHECK(saw(s, EV_PIECE_PLACED, 0, &index), "%s: %s", id, told(s, 0));
    if (index == NONE32) { sim_destroy(s); return; }
    const float skill = p->skill[SKILL_BUILDING];
    s->tick += (u64)(seconds * SIM_HZ);
    s->pieces[index].hp = d->hp * health;
    order(&D, 0, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = index, .slots = NO_SLOTS });
    tick(s, &D);
    CHECK(saw(s, EV_PIECE_REMOVED, 0, 0), "%s: %s", id, told(s, 0));
    for (int k = 0; k < d->cost_count; k++) {
        const int cost = d->cost[k].count, want = maxi((int)((float)cost * share + 0.5f), cost == 1 ? least : 0);
        const long got = parts(s, d, k) - (before[k] - cost);
        CHECK(got == want, "%s after %.0f s at %.0f%%: %ld of %d %s, not %d", id, (double)seconds, (double)(health * 100), got, cost, C.items[d->cost[k].item].id, want);
    }
    CHECK((p->skill[SKILL_BUILDING] < skill) == (share >= 1), "placing and taking back teaches nothing");
    sim_destroy(s);
}
static void test_taking_back(void) {
    static const char *const ids[] = { "water_pump", "campfire", "workbench", "generator" };
    for (size_t i = 0; i < COUNT(ids); i++) {
        taken(ids[i], 5, 1, 1, 1);
        taken(ids[i], 110, 1, 1, 1);
        taken(ids[i], 130, 1, 0.5f, 1);                      /* later half, and no single part is lost */
        taken(ids[i], 130, 0.95f, 0.5f, 1);                  /* a little weather is no damage */
        taken(ids[i], 5, 0.5f, 0.25f, 0);                    /* shot at: what is left of it */
    }
}

/* --- shade, and which button --- */

static float noon_heat(int doing, float tall) {
    sim *s = world();
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) s->ground->biome[i] = BIOME_DESERT;
    s->layout->poi_count = 0;
    s->time = (7 + 0.17) * DAY_SECONDS;
    while (day_fraction(s->time) < 10.0f / 24 || day_fraction(s->time) > 10.1f / 24) s->time += 5;      /* ten in the morning */
    weather_force(&s->weather, WEATHER_HEAT_WAVE, 480);
    for (int i = 0; i < 90 * SIM_HZ; i++) weather_tick(&s->weather, &s->rng, s->time, SIM_DT);
    const vec3 o = ground_at(s, 300, 300), sun = sun_direction(s->time);
    const float r = hypotf(sun.x, sun.z);
    const box rock = { { 0, tall / 2, 0 }, { 0.8f, tall / 2, 0.8f } };
    if (tall > 0) phys_add(s->phys, BODY_NODE, 0, v3_add(o, v3(sun.x / r * 1.25f, 0, sun.z / r * 1.25f)), 0, 1, &rock, 1);
    player *const p = &s->players[0];
    put_player(s, 0, 300, 300);
    p->life = (survival){ .health = 100, .stamina = 100, .food = 90, .water = 90, .body_temp = 37 };
    p->crouching = doing == 1; if (doing == 2) { p->doing = DOING_EMOTE; p->doing_arg = EMOTE_SIT; }
    for (int i = 0; i < 60 * SIM_HZ; i++) { s->event_count = 0; survival_tick(s); s->tick++; }
    const float t = p->life.body_temp;
    sim_destroy(s);
    return t;
}
static void test_shade(void) {
    static const char *const how[] = { "standing", "crouching", "sitting" };
    const float open = noon_heat(0, 0);
    for (int doing = 0; doing < 3; doing++) for (int tall = 0; tall < 2; tall++) {
        const float t = noon_heat(doing, tall ? 1.6f : 2.4f);
        printf("  ten in the morning, heat wave, a rock of %.1f m, %-9s: body %.2f after a minute, in the open %.2f\n", tall ? 1.6 : 2.4, how[doing], (double)t, (double)open);
        if (doing || !tall) CHECK(t < open - 0.1f);
    }
}

static void test_button(void) {
    sim *s = world_flat(5);
    D = (driver){ .r = rng_seed(1) };
    int rock = -1;
    for (int i = 0; i < s->layout->node_count && rock < 0; i++) if (!strcmp(C.nodes[s->layout->nodes[i].type].id, "rock_c")) rock = i;
    CHECK(rock >= 0);
    s->event_count = 0;
    node_pick(s, 0, (u32)rock);
    CHECK(!strcmp(told(s, 0), "Small rock: needs a tool that can mine"), "%s", told(s, 0));
    s->players[0].bag[0] = stack_make(&C, item_of("pickaxe_stone"), 1, 50); s->players[0].hotbar = 0;
    s->event_count = 0;
    node_pick(s, 0, (u32)rock);
    CHECK(!strcmp(told(s, 0), "Small rock: use the left mouse button"), "%s", told(s, 0));
    sim_destroy(s);
}

/* --- bodies --- */

/* A dead one is aimed at where it lies, from its feet to its head, and from all around; not where it stood nor beside it */
static void test_bodies(void) {
    /* What the poses of the models measure: along the body, metres behind (-) and ahead of (+) where it stood, by the number of its death */
    static const struct { const char *id; float back, middle, front; int which; } lies[] = {
        { "wolf", 0.5f, 0, -0.55f, 0 }, { "boar", 0.5f, 0, -0.55f, 0 }, { "deer", 0.55f, 0, -0.6f, 0 }, { "bear", 0.8f, 0, -0.9f, 0 }, { "crawler", 0.65f, 0, -0.48f, 0 },
        { "mutant", 1.8f, 0.8f, 0, 0 }, { "mutant", 0.95f, 0, -0.85f, 1 }, { "mutant", 1.8f, 0.8f, 0, 2 }, { "mutant", 0.95f, 0, -0.8f, 3 }, { "scavenger", 1.65f, 0.8f, 0, 0 }, { "scavenger", 0.85f, 0, -0.75f, 1 },
        { "scavenger_heavy", 1.8f, 0.8f, 0, 2 }, { "scavenger_heavy", 1.0f, 0, -0.8f, 3 }, { "drone_scout", 0.2f, 0, -0.2f, 0 }, { "drone_assault", 0.5f, 0, -0.5f, 0 } };
    for (size_t k = 0; k < COUNT(lies); k++) for (int turned = 0; turned < 3; turned++) {
        sim *s = world();
        s->cheats.no_ai = 1;
        const vec3 o = ground_at(s, 300, 300);
        int i = -1;                                           /* the number of its slot says how it falls */
        do i = creature_spawn(s, creature_of(lies[k].id), o, 0); while (i >= 0 && (i & 3) != lies[k].which);
        for (int j = 0; j < s->creature_top; j++) if (j != i) s->creatures[j].used = 0;
        s->creatures[i].yaw = (float)turned * 1.3f;
        s->creatures[i].body.pos = o;
        player *const p = &s->players[0];
        put_player(s, 0, 300, 304);
        creature_damage(s, (u32)i, 1e6f, DMG_BLUNT, o, 0);
        for (int t = 0; t < 2 * SIM_HZ; t++) tick(s, &D);
        const creature *const c = &s->creatures[i];
        CHECK(c->used && c->mode == CM_DEAD);
        const float along[] = { lies[k].back, lies[k].middle, lies[k].front };
        for (int around = 0; around < 8; around++) for (int at = 0; at < 4; at++) {
            const float a = (float)around * PI_F / 4;
            const vec3 mid = v3_add(c->body.pos, yaw_rotate(v3(0, 0, lies[k].middle), c->yaw));
            put_player(s, 0, mid.x + 2.4f * cosf(a), mid.z + 2.4f * sinf(a));
            /* The last one: past its flank, on the far side, where nothing lies */
            const vec3 aim = at < 3 ? v3_add(c->body.pos, yaw_rotate(v3(0, 0.1f, along[at]), c->yaw)) : v3(mid.x + 5 * cosf(a), c->body.pos.y, mid.z + 5 * sinf(a));
            const vec3 to = v3_sub(aim, player_eye(s, 0));
            D.in[0].yaw = atan2f(-to.x, -to.z); D.in[0].pitch = atan2f(to.y, hypotf(to.x, to.z));
            tick(s, &D);
            const int hit = p->target.kind == BODY_CREATURE && p->target.index == (u32)i;
            const int loot = p->target.kind == BODY_LOOT && s->containers[p->target.index].owner == (u32)i;
            CHECK(at < 3 ? hit || loot : !hit && !loot, "%s, death %d, turned %d, from side %d, %s: kind %d", lies[k].id, lies[k].which, turned, around, at < 3 ? at ? at > 1 ? "its front" : "its middle" : "its back" : "away from it", p->target.kind);
            if (at < 3 && corpse_of(s, (u32)i) != NONE32 && !around) {
                order(&D, 0, (sim_cmd){ .kind = CMD_INTERACT, .slots = NO_SLOTS });
                tick(s, &D);
                CHECK(p->open_container == corpse_of(s, (u32)i), "%s: E finds nothing, %s", lies[k].id, told(s, 0));
                order(&D, 0, (sim_cmd){ .kind = CMD_CLOSE, .slots = NO_SLOTS });
                tick(s, &D);
            }
        }
        /* Nothing any more where the head of a standing one was */
        put_player(s, 0, c->body.pos.x + 2.4f, c->body.pos.z);
        D.in[0].yaw = PI_F / 2; D.in[0].pitch = 0;
        tick(s, &D);
        CHECK(p->target.kind == BODY_NONE, "%s: aimed at the air above the body", lies[k].id);
        sim_destroy(s);
    }
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    test_waking();
    test_shelter();
    test_night();
    test_taking_back();
    test_shade();
    test_button();
    test_bodies();
    if (g_fails) { printf("newcomer: %d failures\n", g_fails); return 1; }
    puts("newcomer: ok");
    return 0;
}
