/* Many players in one world: the same game twice, nothing doubled, everybody's own knowledge, creatures that pick
 * somebody, wildlife per area, coming and going, and saving all of it.
 * PLAYERS_TIME=1 also prints what a tick costs with 1 and with 128 players (meant for build/plain/test_players). */
#include "players_fixture.h"

#define SAVE "build/tests/players.sav"

/* Dry places far from each other on the generated world */
static int land(const sim *s, vec3 *out, int max) {
    int n = 0;
    for (int gz = -4; gz <= 4 && n < max; gz++) for (int gx = -4; gx <= 4 && n < max; gx++) {
        const float x = (float)gx * 380 + 60, z = (float)gz * 380 - 40;
        const float h = terrain_height(s->ground, x, z);
        if (h > SEA_LEVEL + 3 && h < 400 && fabsf(terrain_height(s->ground, x + 4, z) - h) < 2 && fabsf(terrain_height(s->ground, x, z + 4) - h) < 2) out[n++] = v3(x, h, z);
    }
    return n;
}

/* A quarter stays at the shore where everybody starts, the others stand in groups of eight all over the map */
static void scatter(sim *s) {
    vec3 spot[24];
    const int spots = land(s, spot, COUNT(spot)), top = s->player_top;
    CHECK(spots >= 12, "%d dry places", spots);
    for (int w = top / 4; w < top && spots; w++) {
        const int g = (w - top / 4) / 8 % spots, k = (w - top / 4) % 8;
        put_player(s, (u32)w, spot[g].x + 2.5f * cosf((float)k * 0.785f), spot[g].z + 2.5f * sinf((float)k * 0.785f));
    }
}

static sim *busy_world(int count, int real) {
    sim *s = real ? world_real() : world_flat(5);
    if (count > 1) crowd(s, count);
    if (real && count > 8) scatter(s);
    else if (count > 1) {                        /* nothing is built where people arrive: a walk away from it */
        vec3 spot[1];
        const vec3 start = s->layout->pois[0].pos, at = real && land(s, spot, 1) ? spot[0] : clearing(s, start.x + 90, start.z, 10);
        for (int w = 0; w < count; w++) put_player(s, (u32)w, at.x + 2.5f * cosf((float)w * 0.785f), at.z + 2.5f * sinf((float)w * 0.785f));
    }
    /* Neighbours who build side by side are a crew: the groups of eight, or all of a handful */
    static driver setup;
    setup = (driver){ 0 };
    for (int first = count > 8 ? count / 4 : 0; count > 1 && first < count; first += 8) {
        u32 who[8];
        char name[NAME_SIZE];
        const int n = mini(8, count - first);
        for (int k = 0; k < n; k++) who[k] = (u32)(first + k);
        snprintf(name, sizeof name, "Camp %d", first / 8);
        crew_up(s, &setup, name, who, n);
    }
    for (int w = 0; w < count; w++) kit(s, (u32)w, 3);
    return s;
}

/* The halfway point: fresh physics bodies and one tick without orders, on both sides of a save alike. A loaded game
 * has its bodies in another order than a running one, and what the players look at is not saved. */
static void halfway(sim *s, driver *d) {
    sim_rebuild(s);
    for (int i = 0; i < s->piece_top; i++) s->pieces[i].placed = 0;      /* nor what was only just built */
    d->n = 0;
    tick(s, d);
}
static void play(sim *s, driver *d, int from, int to, u64 *marks) {
    for (int t = from; t < to; t++) {
        drive(d, s);
        tick(s, d);
        if (t % 50 == 49) marks[t / 50] = sim_hash(s);
    }
}

static void test_same_game(int count, int ticks, int real) {
    enum { MARKS = 64 };
    u64 ma[MARKS] = { 0 }, mb[MARKS] = { 0 }, mc[MARKS] = { 0 };
    static driver da, db, dc;
    const int half = ticks / 2 / 50 * 50;
    char error[128] = "";
    memset(refusals, 0, sizeof refusals); refusals_early = 0;

    sim *a = busy_world(count, real);
    da = (driver){ .r = rng_seed(77), .kinds = ALL_KINDS };
    const double t0 = now_ms();
    play(a, &da, 0, half, ma);
    CHECK(sim_save(a, SAVE) == 0);
    const u64 saved = sim_hash(a);
    dc = da;
    halfway(a, &da);
    play(a, &da, half, ticks, ma);
    const double ms = (now_ms() - t0) / ticks;

    sim *b = busy_world(count, real);
    db = (driver){ .r = rng_seed(77), .kinds = ALL_KINDS };
    play(b, &db, 0, half, mb);
    halfway(b, &db);
    play(b, &db, half, ticks, mb);

    /* From the file, into a world that knows nothing yet */
    sim *c = real ? world_real() : world_flat(5);
    CHECK(sim_load(c, SAVE, error, sizeof error) == 0, "%s", error);
    CHECK(sim_hash(c) == saved, "what was loaded is not what was saved");
    CHECK(c->player_top == count && (count == 1 || c->rules.online));
    halfway(c, &dc);
    play(c, &dc, half, ticks, mc);

    int same = 1, loaded = 1, moved = 0, built = 0, crafted = 0, deaths = 0;
    for (int i = 0; i < ticks / 50; i++) {
        same &= ma[i] == mb[i];
        if (i >= half / 50) loaded &= ma[i] == mc[i];
        moved += i && ma[i] != ma[i - 1];
    }
    CHECK(same, "%d players: two runs of the same game differ", count);
    CHECK(loaded, "%d players: the loaded game plays on differently", count);
    CHECK(moved == ticks / 50 - 1, "the game stands still");
    for (int w = 0; w < count; w++) { built += (int)a->players[w].stats.built; crafted += (int)a->players[w].stats.crafted; deaths += (int)a->players[w].stats.deaths; }
    int live = 0;
    for (int i = 0; i < MAX_CREATURES; i++) live += a->creatures[i].used && a->creatures[i].mode != CM_DEAD;
    CHECK(built > 0 && crafted > 0, "nothing happened: %d built, %d crafted", built, crafted);
    printf("  %3d players, %d ticks on %s ground: same twice and after loading. %d built, %d crafted, %d deaths, %d pieces, %d creatures; refused %d (%d of them never honest); %.3f ms per tick\n",
           count, ticks, real ? "real" : "flat", built, crafted, deaths, a->piece_top, live, refusals[1] + refusals[2] + refusals[3] + refusals[4] + refusals[5] + refusals[6] + refusals[7] + refusals[8] + refusals[9] + refusals[10] + refusals[11], refusals_early, ms);
    /* The driver sends what a client could send: values and indexes are always in range. What it gets refused is
     * being dead, things that are gone, too far, out of sight or not open. */
    CHECK(refusals_early == 0, "an honest client was told it cheats: value %d, index %d, far %d, flood %d", refusals[REFUSE_VALUE], refusals[REFUSE_INDEX], refusals[REFUSE_REACH_FAR], refusals[REFUSE_FLOOD]);
    sim_destroy(a); sim_destroy(b); sim_destroy(c);
}

/* --- nothing doubled --- */

static void same_counts(const sim *s, const long *before, const char *when) {
    long now[MAX_ITEMS];
    count_items(s, now);
    for (int i = 0; i < C.item_count; i++)
        if (now[i] != before[i]) { CHECK(now[i] == before[i], "%s: %ld %s became %ld", when, before[i], C.items[i].id, now[i]); return; }
}

/* Eight people around two chests and a pile on the ground, moving things as fast as they can. Nothing is made, used
 * or broken here, so every single item has to be there at the end. */
static void test_nothing_doubled(void) {
    enum { PEOPLE = 8 };
    sim *s = world_flat(9);
    crowd(s, PEOPLE);
    s->cheats.no_ai = s->cheats.no_weather = 1;
    static driver d;
    d = (driver){ .r = rng_seed(5), .kinds = KIND(CMD_MOVE_STACK) | KIND(CMD_DROP_STACK) | KIND(CMD_QUICK_MOVE) | KIND(CMD_SORT_BAG) | KIND(CMD_ATTACH_PART) | KIND(CMD_DETACH_PART) | KIND(CMD_INTERACT) |
                                         KIND(CMD_USE_PIECE) | KIND(CMD_SELECT_HOTBAR) | KIND(CMD_CLOSE) };
    const vec3 site = clearing(s, 300, 300, 9);
    for (int w = 0; w < PEOPLE; w++) put_player(s, (u32)w, site.x + 4.2f * cosf((float)w * 0.785f), site.z + 4.2f * sinf((float)w * 0.785f));
    memset(s->players[0].known, 1, (size_t)C.research_count);
    s->players[0].cheats.build_free = 1;
    tick(s, &d);
    { u32 all[PEOPLE]; for (u32 w = 0; w < PEOPLE; w++) all[w] = w; crew_up(s, &d, "Eight at a chest", all, PEOPLE); }      /* strangers would find it locked */
    const u32 floor = build_looking(s, &d, 0, "foundation_wood", site);
    CHECK(floor != NONE32);
    const vec3 top = floor != NONE32 ? s->pieces[floor].pos : site;
    const u32 chest[2] = { build_looking(s, &d, 0, "chest_wood", v3_add(top, v3(0.6f, 0, 0))), build_looking(s, &d, 4, "chest_wood", v3_add(top, v3(-0.7f, 0, 0))) };
    CHECK(chest[0] != NONE32 && chest[1] == NONE32, "the second builder knows nothing and pays nothing");
    s->players[4].cheats.build_free = 1;
    memset(s->players[4].known, 1, (size_t)C.research_count);
    const u32 other = build_looking(s, &d, 4, "chest_wood", v3_add(top, v3(-0.7f, 0, 0)));
    CHECK(other != NONE32);
    s->players[0].cheats.build_free = s->players[4].cheats.build_free = 0;
    if (chest[0] == NONE32 || other == NONE32) { sim_destroy(s); return; }
    /* Everybody steps up to the edge of the floor */
    for (int w = 0; w < PEOPLE; w++) put_player(s, (u32)w, top.x + 2.1f * cosf((float)w * 0.785f + 0.39f), top.z + 2.1f * sinf((float)w * 0.785f + 0.39f));

    /* Things that keep: no food, nothing that burns down in the hand */
    rng r = rng_seed(31);
    int kinds = 0;
    for (int w = 0; w < PEOPLE; w++)
        for (int k = 0; k < 14; k++) {
            const int item = (int)rng_below(&r, (u32)C.item_count);
            const item_def *def = &C.items[item];
            if (def->kind == ITEM_CONSUMABLE || def->spoil_hours > 0) continue;
            kinds++;
            player_give(s, (u32)w, stack_make(&C, item, 1 + (int)rng_below(&r, def->stack_max), 30 + (int)rng_below(&r, 60)));
        }
    for (int w = 0; w < PEOPLE; w++) {       /* everybody looks at a chest and opens it */
        const vec3 to = v3_sub(piece_center(s, w % 2 ? chest[0] : other), player_eye(s, (u32)w));
        d.in[w].yaw = atan2f(-to.x, -to.z); d.in[w].pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z));
    }
    tick(s, &d);
    for (int w = 0; w < PEOPLE; w++) order(&d, (u32)w, (sim_cmd){ .kind = CMD_INTERACT });
    tick(s, &d);
    int open = 0;
    for (int w = 0; w < PEOPLE; w++) open += s->players[w].open_container != NONE32;
    CHECK(open == PEOPLE, "%d of %d have a chest open", open, PEOPLE);

    /* Two hands on one stack in the same tick: one of them gets it */
    const int plank = item_of("plank");
    const u32 shared = s->players[1].open_container;
    CHECK(shared == s->players[3].open_container && shared < MAX_CONTAINERS);
    for (int k = 0; k < CONTAINER_SLOTS; k++) s->containers[shared].slot[k] = EMPTY_STACK;
    s->containers[shared].slot[0] = stack_make(&C, plank, 10, 50);
    long before[MAX_ITEMS];
    count_items(s, before);
    const int had1 = slots_count(s->players[1].bag, BAG_SLOTS, plank), had3 = slots_count(s->players[3].bag, BAG_SLOTS, plank);
    order(&d, 1, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 });
    order(&d, 3, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 });
    tick(s, &d);
    const int got1 = slots_count(s->players[1].bag, BAG_SLOTS, plank) - had1, got3 = slots_count(s->players[3].bag, BAG_SLOTS, plank) - had3;
    CHECK(got1 + got3 == 10 && (got1 == 10 || got1 == 0) && stack_empty(&s->containers[shared].slot[0]), "%d and %d of 10", got1, got3);
    same_counts(s, before, "two hands on one stack");

    /* And now everybody at once, for a minute and a half. People stay where they are: the chests stay open */
    int moves = 0;
    for (int t = 0; t < 5400 && !g_fails; t++) {
        drive(&d, s);
        for (int w = 0; w < PEOPLE; w++) { d.in[w].move_x = d.in[w].move_z = 0; d.in[w].jump = d.in[w].attack = d.in[w].aim = 0; }
        for (int i = 0; i < d.n; i++) if (d.cmd[i].kind == CMD_USE_PIECE) d.cmd[i].a = d.cmd[i].who % 2 ? chest[0] : other;   /* the piece numbers of the chests */
        moves += d.n;
        tick(s, &d);
        if (t % 60 == 0) same_counts(s, before, "moving things");
    }
    same_counts(s, before, "at the end");
    long now[MAX_ITEMS], total = 0, in_boxes = 0, on_ground = 0;
    count_items(s, now);
    for (int i = 0; i < C.item_count; i++) total += now[i];
    for (int i = 0; i < MAX_CONTAINERS; i++) if (s->containers[i].used && s->containers[i].kind == 0) for (int k = 0; k < CONTAINER_SLOTS; k++) in_boxes += s->containers[i].slot[k].count * !stack_empty(&s->containers[i].slot[k]);
    for (int i = 0; i < MAX_DROPS; i++) on_ground += s->drops[i].used ? s->drops[i].stack.count : 0;
    CHECK(in_boxes > 0 && on_ground > 0 && moves > 3000, "the test did not move much: %ld in boxes, %ld on the ground, %d orders", in_boxes, on_ground, moves);
    printf("  %d people, 2 chests, %d orders: all %ld items of %d kinds still there (%ld in the chests, %ld on the ground)\n", PEOPLE, moves, total, kinds, in_boxes, on_ground);
    sim_destroy(s);
}

/* 128 people doing everything at once. Things are made, eaten, worn out, burnt and looted, so one kind is counted
 * that the tests add to the game: a token that no recipe, piece, crate or creature takes or gives, that is no food,
 * fuel or ammunition and cannot be taken apart. Of that there can only ever be as much as was handed out. */
static int add_token(void) {
    const int i = C.item_count++;
    item_def *const d = &C.items[i];
    *d = C.items[item_of("stone")];
    snprintf(d->id, sizeof d->id, "token");
    snprintf(d->name, sizeof d->name, "Token");
    d->kind = ITEM_MISC; d->material = 0xff; d->fuel = 0; d->spoil_hours = 0; d->insight = 0; d->stack_max = 50; d->attack = 0;
    d->teaches = d->ammo = NONE16;
    for (int k = 0; k < 4; k++) d->salvage[k] = (amount){ NONE16, 0 };
    const item_stack st = stack_make(&C, i, 1, 50);
    int used = 0;
    for (int r = 0; r < C.recipe_count; r++) for (int k = 0; k < C.recipes[r].input_count; k++) used += ingredient_matches(&C, &C.recipes[r].inputs[k], &st);
    CHECK(!used, "%d recipes would take the token", used);
    return i;
}

static void test_crowd_keeps_count(void) {
    const int marked = add_token();
    sim *s = busy_world(MAX_PLAYERS, 1);
    static driver d;
    d = (driver){ .r = rng_seed(12), .kinds = ALL_KINDS };
    for (int w = 0; w < MAX_PLAYERS; w++) player_give(s, (u32)w, stack_make(&C, marked, 7, 50));
    long before[MAX_ITEMS], now[MAX_ITEMS];
    count_items(s, before);
    CHECK(before[marked] >= 7 * MAX_PLAYERS);
    int worst = 0;
    for (int t = 0; t < 900; t++) {
        drive(&d, s);
        tick(s, &d);
        if (t % 30 != 29) continue;
        count_items(s, now);
        if (now[marked] > before[marked]) worst = maxi(worst, (int)(now[marked] - before[marked]));
    }
    count_items(s, now);
    CHECK(worst == 0, "%d %s too many at some point", worst, C.items[marked].id);
    /* It can only go missing with a full drop table or a dead player's things that nobody fetched in time: not here */
    CHECK(now[marked] == before[marked], "%ld %s became %ld", before[marked], C.items[marked].id, now[marked]);
    printf("  128 people, 900 ticks of everything: still %ld %s\n", now[marked], C.items[marked].id);
    sim_destroy(s);
    C.item_count--;
}

/* --- what one learns is one's own --- */

static void test_own_knowledge(void) {
    sim *s = world_flat(3);
    crowd(s, 3);
    s->cheats.no_ai = 1;
    static driver d;
    d = (driver){ .kinds = ALL_KINDS };
    player *const a = &s->players[0], *const b = &s->players[1];
    const vec3 site = clearing(s, 200, 200, 10);
    for (int w = 0; w < 3; w++) put_player(s, (u32)w, site.x + 1.5f * (float)w, site.z);

    /* A blueprint teaches the one who reads it */
    int print = -1;
    for (int i = 0; i < C.item_count && print < 0; i++) if (C.items[i].teaches != NONE16) print = i;
    CHECK(print >= 0);
    const int taught = C.items[print].teaches;
    player_give(s, 0, stack_make(&C, print, 1, 50));
    int slot = 0;
    while (slot < BAG_SLOTS && (stack_empty(&a->bag[slot]) || a->bag[slot].item != print)) slot++;
    order(&d, 0, (sim_cmd){ .kind = CMD_USE_ITEM, .a = (u32)slot });
    tick(s, &d);
    CHECK(a->known[taught] && !b->known[taught] && !s->players[2].known[taught], "a blueprint read by one: %d %d %d", a->known[taught], b->known[taught], s->players[2].known[taught]);

    /* Skill comes from one's own work, and the news of it goes to nobody else */
    skill_gain(s, 1, SKILL_BUILDING, 30);
    CHECK(b->skill[SKILL_BUILDING] > 0 && a->skill[SKILL_BUILDING] == 0);
    int heard = 0;
    for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_SKILL_UP) heard += 1 + 10 * sim_event_for(s, &s->events[i], 0) + 100 * sim_event_for(s, &s->events[i], 1);
    CHECK(heard % 10 >= 1 && heard / 10 % 10 == 0 && heard / 100 >= 1, "who heard of the skill: %d", heard);

    /* Research at one table: the one who pays learns, the other still cannot build it */
    crew_up(s, &d, "One table", (const u32[]){ 0, 1 }, 2);
    memset(a->known, 1, (size_t)C.research_count);              /* to put a table there at all */
    a->cheats.build_free = 1;
    const u32 floor = build_looking(s, &d, 0, "foundation_wood", ground_at(s, site.x + 1, site.z - 3.5f));
    const u32 table = floor != NONE32 ? build_looking(s, &d, 0, "research_table", s->pieces[floor].pos) : NONE32;
    CHECK(table != NONE32);
    a->cheats.build_free = 0;
    memset(a->known, 0, sizeof a->known);
    if (table != NONE32) {
        for (int w = 0; w < 2; w++) order(&d, (u32)w, (sim_cmd){ .kind = CMD_USE_PIECE, .a = table });
        tick(s, &d);
        CHECK(a->open_device == s->pieces[table].device && b->open_device == s->pieces[table].device, "both at one table: %s / %s", told(s, 0), told(s, 1));
        a->insight = 100000; b->insight = 0;
        for (int i = 0; i < C.item_count; i++) a->studied[i] = 1;          /* has had everything in the hands */
        int topic = -1;
        const char *why = "";
        for (int i = 0; i < C.research_count && topic < 0; i++) if (research_can(s, 0, i, &why)) topic = i;
        CHECK(topic >= 0, "nothing to research: %s", why);
        if (topic >= 0) {
            CHECK(!research_can(s, 1, topic, &why));
            const u32 had = a->insight;
            order(&d, 1, (sim_cmd){ .kind = CMD_RESEARCH, .a = (u32)topic });          /* the poor one first: nothing */
            order(&d, 0, (sim_cmd){ .kind = CMD_RESEARCH, .a = (u32)topic });
            tick(s, &d);
            CHECK(a->known[topic] == 1 && !b->known[topic] && a->insight < had && b->insight == 0, "research %s: %d %d", C.research[topic].id, a->known[topic], b->known[topic]);
            CHECK(saw(s, EV_RESEARCHED, 0, 0) && !saw(s, EV_RESEARCHED, 1, 0));
            int recipe = -1;
            for (int i = 0; i < C.recipe_count && recipe < 0; i++) if (C.recipes[i].research == topic) recipe = i;
            if (recipe >= 0) CHECK(recipe_known(s, 0, recipe) && !recipe_known(s, 1, recipe));
        }
    }

    /* Taking a thing apart gives insight to the one who does it */
    const u32 insight_b = b->insight;
    int toy = -1;
    for (int i = 0; i < C.item_count && toy < 0; i++) if (C.items[i].salvage[0].item != NONE16 && C.items[i].insight > 0 && C.items[i].stack_max == 1) toy = i;
    CHECK(toy >= 0);
    for (int i = 0; i < BAG_SLOTS; i++) b->bag[i] = EMPTY_STACK;
    b->bag[0] = stack_make(&C, toy, 1, 50);
    memset(a->studied, 0, sizeof a->studied);
    order(&d, 1, (sim_cmd){ .kind = CMD_DISMANTLE, .a = 0 });
    tick(s, &d);
    CHECK(b->insight > insight_b && b->studied[toy] && !a->studied[toy], "taking a %s apart: %u -> %u", C.items[toy].id, insight_b, b->insight);

    /* The climate station is everybody's */
    CHECK(sizeof s->climate_stage == 1);
    sim_destroy(s);
    printf("  blueprints, skills, research and insight stay with their player\n");
}

/* --- creatures pick somebody --- */

static int spawn_near(sim *s, const char *id, float x, float z) {
    const int c = creature_spawn(s, creature_of(id), ground_at(s, x, z), 0);
    CHECK(c >= 0);
    return c;
}

static void test_creatures_choose(void) {
    sim *s = world_flat(4);
    crowd(s, 3);
    s->cheats.no_weather = 1;
    s->time = 0.5 * DAY_SECONDS;
    static driver d;
    d = (driver){ .kinds = ALL_KINDS };
    /* 0 and 1 stand 70 m apart, 2 is on the other side of the map */
    const vec3 field = clearing(s, 500, 500, 14);        /* no tree between the wolf and its neighbour */
    put_player(s, 0, field.x - 70, field.z); put_player(s, 1, field.x, field.z); put_player(s, 2, -900, -900);
    s->players[0].cheats.god = s->players[2].cheats.god = 1;
    const int wolf = spawn_near(s, "wolf", field.x - 12, field.z);    /* 12 m from player 1, looking at them */
    s->creatures[wolf].yaw = s->creatures[wolf].target_yaw = atan2f(-12, 0);
    int bitten[3] = { 0 }, chased = 0;
    for (int t = 0; t < 900; t++) {
        tick(s, &d);
        s->players[1].life.health = 100; s->players[1].life.bleeding = 0;
        if (s->creatures[wolf].mode == CM_CHASE || s->creatures[wolf].mode == CM_ATTACK) { chased++; CHECK(s->creatures[wolf].target == 1, "the wolf goes for %d", s->creatures[wolf].target); }
        for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_CREATURE_ATTACK && s->events[i].index == (u32)wolf) bitten[1]++;
        for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_PLAYER_HURT && s->events[i].who < 3) bitten[s->events[i].who] += 100;
    }
    CHECK(chased > 60 && bitten[1] % 100 > 0, "the wolf never went for its neighbour: %d ticks of chase, %d attacks", chased, bitten[1]);
    CHECK(bitten[1] >= 100 && bitten[0] == 0 && bitten[2] == 0, "who got hurt: %d %d %d", bitten[0] / 100, bitten[1] / 100, bitten[2] / 100);

    /* Who hurts it gets its attention: player 0 comes up and strikes */
    put_player(s, 0, s->creatures[wolf].body.pos.x - 6, s->creatures[wolf].body.pos.z);
    s->creatures[wolf].hp = 1e6f;
    creature_damage(s, (u32)wolf, 5, DMG_SLASH, s->players[0].body.pos, 0);
    CHECK(s->creatures[wolf].target == 0, "struck by 0, it minds %d", s->creatures[wolf].target);

    /* Without the rule, no player hurts another: an arrow and a blast */
    for (int w = 0; w < 3; w++) { s->players[w].cheats.god = 0; s->players[w].life.health = 100; }
    s->cheats.no_ai = 1;
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used) s->creatures[i].mode = CM_DEAD;
    put_player(s, 0, field.x, field.z + 6); put_player(s, 1, field.x, field.z);
    tick(s, &d);
    const float health = s->players[1].life.health;
    player_damage(s, 1, 30, DMG_SLASH, s->players[0].body.pos, 0, HARM_NONE, 0);
    explosion(s, v3_add(s->players[1].body.pos, v3(1, 0.5f, 0)), 6, 80, 0);
    CHECK(s->players[1].life.health == health, "hurt by a fellow player: %g -> %g", (double)health, (double)s->players[1].life.health);
    CHECK(!may_hurt(s, 0, 1) && may_hurt(s, 0, 0) && may_hurt(s, NOBODY, 1));
    const projectile shot = { .from_player = 1, .owner = 0, .damage_type = DMG_PIERCE, .kind = PROJ_ARROW, .pos = v3_add(s->players[0].body.pos, v3(0, 1.2f, -0.6f)), .vel = v3(0, 0, -40), .damage = 40, .life = 2, .item = NONE16, .thrown = EMPTY_STACK };
    projectile_launch(s, &shot);
    for (int t = 0; t < 30; t++) tick(s, &d);
    CHECK(s->players[1].life.health >= health, "an arrow from a fellow player hurt");
    s->rules.pvp = 1;                            /* and with it */
    player_damage(s, 1, 30, DMG_SLASH, s->players[0].body.pos, 0, HARM_NONE, 0);
    CHECK(s->players[1].life.health < health && may_hurt(s, 0, 1));
    const float after = s->players[1].life.health;
    projectile_launch(s, &shot);
    for (int t = 0; t < 30; t++) tick(s, &d);
    CHECK(s->players[1].life.health < after, "with the rule on an arrow has to hit");
    sim_destroy(s);
    printf("  a wolf goes for the nearest, then for who struck it; players hurt each other only when the server says so\n");
}

/* --- wildlife per area --- */

static int wildlife(const sim *s, vec3 around, float within) {
    int n = 0;
    for (int i = 0; i < MAX_CREATURES; i++) {
        const creature *c = &s->creatures[i];
        if (!c->used || c->mode == CM_DEAD || c->raid) continue;
        const float x = c->body.pos.x - around.x, z = c->body.pos.z - around.z;
        n += within <= 0 || x * x + z * z < within * within;
    }
    return n;
}
/* shape 0: one alone at a place. 1: sixteen there. 2: sixteen, each somewhere else. Returns the most there were. */
static int settle(int shape, int place, int seconds, int *served) {
    enum { PEOPLE = 16 };
    sim *s = world_real();
    vec3 spot[24];
    const int spots = land(s, spot, COUNT(spot)), people = shape ? PEOPLE : 1;
    if (people > 1) crowd(s, people);
    s->cheats.no_weather = 1;
    for (int w = 0; w < people; w++) {
        const int g = shape == 2 ? w % maxi(spots, 1) : place;
        put_player(s, (u32)w, spot[g].x + (shape == 2 ? 0 : 2.0f * (float)(w % 4)), spot[g].z + (shape == 2 ? 0 : 2.0f * (float)(w / 4)));
        s->players[w].cheats.god = 1;
    }
    static driver d;
    d = (driver){ .kinds = 0 };
    int most = 0;
    for (int t = 0; t < 60 * seconds; t++) {
        tick(s, &d);
        s->time = 0.5 * DAY_SECONDS;             /* the same hour all along */
        if (t % 60 == 0) most = maxi(most, wildlife(s, v3(0, 0, 0), 0));
    }
    *served = 0;
    for (int w = 0; w < people; w++) *served += wildlife(s, s->players[w].body.pos, 210) > 0;
    sim_destroy(s);
    return most;
}
/* How many animals a place holds is a matter of chance and of the land, so two places are added up. A crowd that
 * counted sixteen times would stand out all the same: its area may hold MAX_AMBIENT, sixteen areas hold the world's limit. */
static void test_wildlife(void) {
    int served, unused;
    const int alone = settle(0, 3, 300, &unused) + settle(0, 5, 300, &unused), together = settle(1, 3, 300, &unused) + settle(1, 5, 300, &unused), apart = settle(2, 0, 150, &served);
    printf("  wildlife: one alone %d, 16 in one place %d (two places added up), 16 far apart %d, %d of them with animals around\n", alone, together, apart, served);
    CHECK(alone > 4, "nothing lives here");
    CHECK(together <= alone * 3 / 2 + 6, "a crowd draws more animals than one person: %d against %d", together, alone);
    CHECK(apart >= together && apart >= 3 * alone / 2 && served >= 10, "people far apart have to have wildlife each: %d in all, %d of 16 served", apart, served);
}

/* A server has room for 880 creatures alive and 128 bodies: the full town of the plan, and no more */
static void test_room_for_creatures(void) {
    sim *s = world_flat(11);
    crowd(s, 64);
    for (u32 w = 0; w < 64; w++) put_player(s, w, -1575 + (float)(w % 8) * 450, -1575 + (float)(w / 8) * 450);
    int made = 0, refused = 0;
    for (int k = 0; k < 1100; k++) {
        const vec3 by = s->players[k % 64].body.pos;
        const int c = creature_spawn(s, creature_of(k % 3 ? "deer" : "boar"), ground_at(s, by.x + 20 + (float)(k / 64 % 6) * 4, by.z + 20 + (float)(k / 64 / 6) * 4), 0);
        made += c >= 0; refused += c < 0;
    }
    CHECK(made == 880 && refused == 220 && s->creature_top == 880, "%d made, %d refused, top %d", made, refused, s->creature_top);
    /* 300 die: the newest 128 bodies lie there, and there is room for the living again */
    for (u32 i = 0; i < 300; i++) creature_damage(s, i, 1e6f, DMG_BLUNT, s->creatures[i].body.pos, NOBODY);
    int alive = 0, dead = 0;
    for (int i = 0; i < s->creature_top; i++) { alive += s->creatures[i].used && s->creatures[i].mode != CM_DEAD; dead += s->creatures[i].used && s->creatures[i].mode == CM_DEAD; }
    CHECK(alive == 580 && dead == 300, "%d alive, %d dead", alive, dead);
    for (int k = 0; k < 400; k++) made += creature_spawn(s, creature_of("deer"), ground_at(s, s->players[k % 64].body.pos.x - 25, s->players[k % 64].body.pos.z - 25 - (float)(k / 64) * 3), 0) >= 0;
    alive = dead = 0;
    for (int i = 0; i < s->creature_top; i++) { alive += s->creatures[i].used && s->creatures[i].mode != CM_DEAD; dead += s->creatures[i].used && s->creatures[i].mode == CM_DEAD; }
    CHECK(alive == 880 && dead <= 128 && alive + dead <= MAX_CREATURES && s->creature_top <= MAX_CREATURES, "%d alive, %d dead, top %d", alive, dead, s->creature_top);
    /* And it runs: a second of it */
    static driver d;
    d = (driver){ .r = rng_seed(2), .kinds = 0 };
    for (int i = 0; i < 60; i++) tick(s, &d);
    alive = 0;
    for (int i = 0; i < s->creature_top; i++) alive += s->creatures[i].used && s->creatures[i].mode != CM_DEAD;
    CHECK(alive <= 880 && alive > 700, "%d alive a second later", alive);
    sim_destroy(s);
}

/* --- coming and going --- */

static void test_join_leave(void) {
    sim *s = world_real();
    static driver d;
    d = (driver){ .kinds = ALL_KINDS };
    s->cheats.no_ai = 1;
    CHECK(sim_player_add(s) == -1, "a game of one's own takes nobody else");
    CHECK(sim_player_return(s, 9) == 0, "nobody's slot");
    sim_go_online(s);
    for (int i = 1; i < MAX_PLAYERS; i++) CHECK(sim_player_add(s) == i);
    CHECK(sim_player_add(s) == -1 && s->player_top == MAX_PLAYERS, "the 129th");
    /* Everybody starts at the shore, dry, with room around */
    const vec3 start = s->layout->pois[0].pos;
    float nearest = 1e9f, widest = 0;
    int wet = 0, armed = 0;
    for (int a = 0; a < MAX_PLAYERS; a++) {
        const vec3 pa = s->players[a].body.pos;
        widest = maxf(widest, hypotf(pa.x - start.x, pa.z - start.z));
        wet += pa.y <= SEA_LEVEL + 0.5f;
        armed += !stack_empty(&s->players[a].bag[0]) && s->players[a].life.health == 100 && !s->players[a].known[0];
        for (int b = 0; b < a; b++) nearest = minf(nearest, v3_dist(pa, s->players[b].body.pos));
    }
    CHECK(nearest >= 0.7f && widest < 80 && wet == 0 && armed == MAX_PLAYERS, "128 at the shore: %.2f m between the closest, %.0f m from the middle, %d wet, %d with their light", (double)nearest, (double)widest, wet, armed);
    for (int t = 0; t < 120; t++) tick(s, &d);        /* they stand: nobody pushes anybody, nobody sinks or flies */
    float moved = 0;
    for (int a = 0; a < MAX_PLAYERS; a++) moved = maxf(moved, hypotf(s->players[a].body.pos.x - s->players[a].spawn.x, s->players[a].body.pos.z - s->players[a].spawn.z));
    CHECK(moved < 0.5f, "standing in a crowd moved somebody by %.2f m", (double)moved);

    /* Number 5 goes. What is theirs stays as it was, they are no longer in the world */
    kit(s, 5, 8);
    skill_gain(s, 5, SKILL_CRAFTING, 12);
    /* No wolf hunts at the camp, so a clearing outside it, the most level one: a floor is built there later */
    vec3 wild = { 0 };
    float rise = 1e9f;
    for (int k = 0; k < 16; k++) {
        const vec3 at = clearing(s, start.x + 95 * cosf((float)k * 0.3927f), start.z + 95 * sinf((float)k * 0.3927f), 6);
        float most = 0;
        for (int e = 0; e < 8; e++) most = maxf(most, fabsf(terrain_height(s->ground, at.x + 2.2f * cosf((float)e * 0.7854f), at.z + 2.2f * sinf((float)e * 0.7854f)) - at.y));
        if (at.y > SEA_LEVEL + 1 && !at_camp(s, v3(at.x - 4, 0, at.z)) && !at_camp(s, at) && most < rise) { rise = most; wild = at; }
    }
    CHECK(rise < 0.3f, "level ground outside the camp: %.2f m", (double)rise);
    put_player(s, 5, wild.x, wild.z);
    put_player(s, 6, wild.x + 3, wild.z);
    tick(s, &d);
    static player kept;
    kept = s->players[5];
    const u64 hash_in = sim_hash(s);
    sim_player_leave(s, 5);
    CHECK(!player_active(s, 5) && s->players[5].used && sim_hash(s) != hash_in);
    order(&d, 5, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    d.in[5] = (sim_input){ .move_z = -1, .attack = 1 };
    tick(s, &d);
    CHECK(refused_as(s, 5, REFUSE_INDEX), "an order from somebody who is away");
    d.in[5] = (sim_input){ 0 };
    CHECK(!memcmp(kept.bag, s->players[5].bag, sizeof kept.bag) && v3_dist(kept.body.pos, s->players[5].body.pos) == 0, "the one who is away was moved or robbed");
    CHECK(sim_player_add(s) == -1, "their slot is still theirs");
    /* A wolf next to where they stood finds only number 6 */
    s->cheats.no_ai = 0;
    s->players[6].cheats.god = 1;
    for (int a = 0; a < MAX_PLAYERS; a++) if (a != 5 && a != 6) s->players[a].cheats.noclip = 1;   /* unseen by animals */
    const int wolf = creature_spawn(s, creature_of("wolf"), ground_at(s, kept.body.pos.x - 4, kept.body.pos.z), 0);
    int minded5 = 0, minded6 = 0;
    for (int t = 0; t < 400 && wolf >= 0; t++) { tick(s, &d); minded5 += s->creatures[wolf].target == 5; minded6 += s->creatures[wolf].target == 6 && s->creatures[wolf].mode >= CM_ALERT; }
    CHECK(wolf >= 0 && minded5 == 0 && minded6 > 0, "the wolf minded the absent one for %d ticks, the one present for %d", minded5, minded6);
    CHECK(s->players[5].life.health == kept.life.health && !s->players[5].life.dead);
    s->cheats.no_ai = 1;
    for (int i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used) s->creatures[i].mode = CM_DEAD;

    /* Somebody builds where they stood. They come back next to it, with all they had and knew */
    memset(s->players[6].known, 1, (size_t)C.research_count);
    s->players[6].cheats.build_free = 1;
    order(&d, 6, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of("foundation_wood"), .pos = v3_add(kept.body.pos, v3(0, 0.3f, 0)) });
    tick(s, &d);
    u32 floor = NONE32;
    CHECK(saw(s, EV_PIECE_PLACED, 6, &floor), "%s", told(s, 6));
    CHECK(sim_player_return(s, 5) == 1 && player_active(s, 5));
    const player *back = &s->players[5];
    u32 body[4];
    CHECK(!phys_sphere(s->phys, v3_add(back->body.pos, v3(0, 1, 0)), 0.5f, BODY_BIT(BODY_PIECE), body, 4), "came back inside a wall");
    CHECK(v3_dist(back->body.pos, kept.body.pos) < 8, "came back %.1f m from where they left", (double)v3_dist(back->body.pos, kept.body.pos));
    CHECK(!memcmp(kept.bag, back->bag, sizeof kept.bag) && !memcmp(kept.known, back->known, sizeof kept.known) && !memcmp(kept.skill, back->skill, sizeof kept.skill) && back->insight == kept.insight);
    for (int t = 0; t < 60; t++) tick(s, &d);
    CHECK(isfinite(back->body.pos.y) && back->body.pos.y > SEA_LEVEL - 1 && !back->life.dead && v3_dist(back->body.pos, kept.body.pos) < 9, "after coming back: %.1f %.1f %.1f", (double)back->body.pos.x, (double)back->body.pos.y, (double)back->body.pos.z);
    CHECK(sim_player_return(s, 5) == 1, "coming back twice is nothing");

    /* What one built is one's own: the neighbour cannot take it down, the builder can */
    put_player(s, 5, s->pieces[floor].pos.x + 1, s->pieces[floor].pos.z + 4.5f);
    put_player(s, 6, s->pieces[floor].pos.x - 1, s->pieces[floor].pos.z + 4.5f);
    for (int w = 5; w <= 6; w++) { const vec3 to = v3_sub(s->pieces[floor].pos, player_eye(s, (u32)w)); d.in[w].yaw = atan2f(-to.x, -to.z); d.in[w].pitch = atan2f(to.y, hypotf(to.x, to.z)); }
    tick(s, &d); tick(s, &d);
    CHECK(s->pieces[floor].owner == 6 && !may_break(s, 5, floor) && may_break(s, 6, floor) && may_break(s, NOBODY, floor));
    order(&d, 5, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor });
    tick(s, &d);
    CHECK(s->pieces[floor].used && !strcmp(told(s, 5), "This is not yours"), "taking down a neighbour's floor: %s", told(s, 5));
    const float hp = s->pieces[floor].hp;
    piece_damage(s, floor, 50, DMG_BLUNT, 5);
    CHECK(s->pieces[floor].hp == hp, "a neighbour damaged it");
    piece_damage(s, floor, 50, DMG_BLUNT, NOBODY);
    CHECK(s->pieces[floor].hp < hp, "the world can damage it");
    order(&d, 6, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = floor });
    tick(s, &d);
    CHECK(!s->pieces[floor].used, "taking down one's own floor: %s", told(s, 6));
    sim_destroy(s);
    printf("  128 join at the shore %.1f m apart at least; one leaves, is left alone, comes back beside what was built there\n", (double)nearest);
}

/* --- nights, beds and graves --- */

static void test_nights_and_graves(void) {
    sim *s = world_flat(6);
    static driver d;
    d = (driver){ .kinds = ALL_KINDS };
    s->cheats.no_ai = s->cheats.no_weather = 1;
    /* Alone, sleep runs the clock fast. With others around it never does */
    s->players[0].life.sleeping = 1;
    CHECK(sim_rate(s) == SLEEP_RATE);
    crowd(s, 3);
    CHECK(!s->players[0].life.sleeping, "going online wakes the sleeper");
    s->time = 0.9 * DAY_SECONDS;                 /* night, or the morning wakes them */
    s->players[0].life.sleeping = s->players[1].life.sleeping = s->players[2].life.sleeping = 1;
    const double before = s->time;
    for (int t = 0; t < 60; t++) tick(s, &d);
    CHECK(s->players[0].life.sleeping && s->players[2].life.sleeping, "they sleep on");
    CHECK(sim_rate(s) == 1 && fabs(s->time - before - 1.0) < 1e-3, "a second of sleep took %.3f s of the day", s->time - before);

    /* What a dead player leaves is theirs to fetch */
    const vec3 site = clearing(s, 100, 100, 8);
    for (int w = 0; w < 3; w++) { s->players[w].life.sleeping = 0; put_player(s, (u32)w, site.x + 1.2f * (float)w, site.z); }
    kit(s, 1, 2);
    tick(s, &d);
    player_damage(s, 1, 10000, DMG_BLUNT, s->players[1].body.pos, NOBODY, HARM_NONE, 0);
    tick(s, &d);
    CHECK(s->players[1].life.dead);
    int grave = -1;
    for (int i = 0; i < s->container_top; i++) if (s->containers[i].used && s->containers[i].kind == 2 && s->containers[i].owner == NONE32) grave = i;
    CHECK(grave >= 0 && s->containers[grave].player == 1, "the grave belongs to %d", grave >= 0 ? s->containers[grave].player : -1);
    if (grave >= 0) {
        const vec3 to = v3_sub(v3_add(s->containers[grave].pos, v3(0, 0.3f, 0)), player_eye(s, 0));
        d.in[0].yaw = atan2f(-to.x, -to.z); d.in[0].pitch = atan2f(to.y, hypotf(to.x, to.z));
        tick(s, &d);
        CHECK(s->players[0].target.kind == BODY_LOOT && s->players[0].target.index == (u32)grave, "looking at the grave: %d %u", (int)s->players[0].target.kind, s->players[0].target.index);
        order(&d, 0, (sim_cmd){ .kind = CMD_INTERACT });
        tick(s, &d);
        CHECK(s->players[0].open_container == NONE32 && !strcmp(told(s, 0), "This is not yours"), "a stranger at the grave: %s", told(s, 0));
        order(&d, 1, (sim_cmd){ .kind = CMD_RESPAWN });
        tick(s, &d);
        put_player(s, 1, site.x + 1.2f, site.z + 0.8f);
        const vec3 mine = v3_sub(v3_add(s->containers[grave].pos, v3(0, 0.3f, 0)), v3_add(s->players[1].body.pos, v3(0, 1.6f, 0)));
        d.in[1].yaw = atan2f(-mine.x, -mine.z); d.in[1].pitch = atan2f(mine.y, hypotf(mine.x, mine.z));
        tick(s, &d); tick(s, &d);
        order(&d, 1, (sim_cmd){ .kind = CMD_INTERACT });
        tick(s, &d);
        CHECK(s->players[1].open_container == (u32)grave, "the owner at the grave: %s (looking at %d %u)", told(s, 1), (int)s->players[1].target.kind, s->players[1].target.index);
    }
    sim_destroy(s);
    printf("  no night is slept away online; a grave opens for its owner only\n");
}

/* --- bases --- */

static void test_bases(void) {
    sim *s = world_flat(8);
    crowd(s, 4);
    s->cheats.no_ai = s->cheats.no_weather = 1;
    static driver d;
    d = (driver){ .kinds = ALL_KINDS };
    for (int w = 0; w < 4; w++) { s->players[w].cheats.build_free = 1; memset(s->players[w].known, 1, (size_t)C.research_count); }
    const vec3 here = clearing(s, 150, 150, 14), there = clearing(s, 600, 600, 10);
    put_player(s, 0, here.x, here.z); put_player(s, 1, here.x + 6, here.z); put_player(s, 2, there.x, there.z); put_player(s, 3, -600, 300);
    tick(s, &d);
    crew_up(s, &d, "Neighbours", (const u32[]){ 0, 1 }, 2);          /* a stranger may not build this close: test_rules.c */
    const u32 a = build_looking(s, &d, 0, "foundation_wood", ground_at(s, here.x, here.z - 4));
    const u32 b = build_looking(s, &d, 1, "foundation_wood", ground_at(s, here.x + 6, here.z - 4));          /* the neighbour builds on */
    const u32 c = build_looking(s, &d, 2, "foundation_wood", ground_at(s, there.x, there.z - 4));
    CHECK(a != NONE32 && b != NONE32 && c != NONE32);
    if (a != NONE32 && b != NONE32 && c != NONE32) {
        const u16 home = s->pieces[a].base, far = s->pieces[c].base;
        CHECK(home < MAX_BASES && s->pieces[b].base == home && far < MAX_BASES && far != home, "bases %d %d %d", s->pieces[a].base, s->pieces[b].base, s->pieces[c].base);
        CHECK(s->bases[home].pieces == 2 && s->bases[far].pieces == 1);
        CHECK(base_member(s, home, 0) && base_member(s, home, 1) && !base_member(s, home, 2) && base_member(s, far, 2));
        CHECK(base_at(s, ground_at(s, here.x + 3, here.z - 4)) == home && base_at(s, ground_at(s, here.x + 200, here.z + 200)) == NONE32);
        /* A raid on one base is the business of the people there */
        raid_start(s, 2, 40);
        CHECK(s->bases[far].raid == RAID_WARNING && s->bases[home].raid == RAID_NONE && s->bases[far].who == 2);
        CHECK(raid_near(s, s->players[2].body.pos) && !raid_near(s, s->players[0].body.pos));
        int heard[4] = { 0 };
        for (int i = 0; i < s->event_count; i++) if (s->events[i].kind == EV_MESSAGE && strstr(s->events[i].text, "engines")) for (u32 w = 0; w < 4; w++) heard[w] += sim_event_for(s, &s->events[i], w);
        CHECK(heard[2] == 1 && heard[0] == 0 && heard[3] == 0, "who hears of the raid: %d %d %d %d", heard[0], heard[1], heard[2], heard[3]);
        /* The last piece of a base goes: so does the base, once no raid is on */
        s->bases[far].raid = RAID_NONE;
        piece_destroy(s, c, NOBODY);
        CHECK(!s->bases[far].used && s->bases[home].used);
        /* Saved and loaded with their owners */
        char error[100] = "";
        const u64 hash = sim_hash(s);
        CHECK(sim_save(s, SAVE) == 0);
        sim *t = world_flat(8);
        CHECK(sim_load(t, SAVE, error, sizeof error) == 0 && sim_hash(t) == hash, "%s", error);
        CHECK(t->pieces[a].owner == 0 && t->pieces[b].owner == 1 && t->pieces[b].base == home && t->bases[home].pieces == 2 && base_at(t, ground_at(t, here.x + 3, here.z - 4)) == home);
        sim_destroy(t);
    }
    sim_destroy(s);
    printf("  neighbours share a base, a raid is for the people of that base\n");
}

/* --- the price --- */

static void timing(void) {
    static driver d;
    for (int round = 0; round < 4; round++) {
        const int count = round < 2 ? 1 : MAX_PLAYERS, busy = round & 1;
        sim *s = busy_world(count, 1);
        d = (driver){ .r = rng_seed(4), .kinds = busy ? ALL_KINDS : 0 };
        for (int w = 0; w < count; w++) s->players[w].cheats.god = 1;
        for (int t = 0; t < 600; t++) { if (busy) drive(&d, s); tick(s, &d); }       /* wildlife arrives */
        double worst = 0, sum = 0;
        enum { TICKS = 3000 };
        for (int t = 0; t < TICKS; t++) {
            if (busy) drive(&d, s);
            const double t0 = now_ms();
            tick(s, &d);
            const double ms = now_ms() - t0;
            sum += ms; worst = maxf((float)worst, (float)ms);
        }
        int live = 0;
        for (int i = 0; i < MAX_CREATURES; i++) live += s->creatures[i].used && s->creatures[i].mode != CM_DEAD;
        printf("  %3d players %s: %.4f ms per tick, worst %.3f ms, %d creatures, %d pieces\n", count, busy ? "pressing buttons" : "standing        ", sum / TICKS, worst, live, s->piece_top);
        sim_destroy(s);
    }
}

int main(void) {
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    if (getenv("PLAYERS_TIME")) { timing(); return 0; }
    test_same_game(1, 1200, 0);
    test_same_game(2, 3200, 0);
    test_same_game(2, 3200, 1);
    test_same_game(MAX_PLAYERS, 600, 1);
    test_nothing_doubled();
    test_crowd_keeps_count();
    test_own_knowledge();
    test_creatures_choose();
    test_wildlife();
    test_room_for_creatures();
    test_join_leave();
    test_nights_and_graves();
    test_bases();
    remove(SAVE); remove(SAVE ".1"); remove(SAVE ".2"); remove(SAVE ".3");
    printf("players: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
