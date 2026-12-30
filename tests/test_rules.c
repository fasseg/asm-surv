/* Who may do what to whom on a server: crews, locks, whose ground it is, stations, harm, leaving and coming back,
 * the records of people who are away, and what all of it looks like in a save file. Every rule is tried the way
 * somebody would who wants to spoil the game for others without being caught cheating. */
#include "players_fixture.h"
#include <fcntl.h>
int dup(int), dup2(int, int), close(int);      /* not <unistd.h>: its link() is the simulation's cable */

#define SAVE "build/tests/rules.sav"
enum { SECOND = SIM_HZ, MINUTE = 60 * SIM_HZ };
#define DAY (86400ull * SIM_HZ)

static sim *S;
static driver D;

/* A flat world with `count` people in it who know everything and pay for nothing, far from where newcomers arrive */
static vec3 world(int count, u64 seed) {
    S = world_flat(seed);
    crowd(S, count);
    S->cheats.no_ai = S->cheats.no_weather = 1;
    memset(&D, 0, sizeof D);
    for (int w = 0; w < count; w++) { memset(S->players[w].known, 1, (size_t)C.research_count); S->players[w].cheats.build_free = 1; }
    /* In the middle of a square of the grid that bases are counted on (16 m), with no tree for a long way */
    const vec3 found = clearing(S, 300, 300, 14), site = ground_at(S, floorf(found.x / 16) * 16 + 6, floorf(found.z / 16) * 16 + 8);
    for (int i = 0; i < S->layout->node_count; i++) {
        if (hypotf(S->layout->nodes[i].pos.x - site.x, S->layout->nodes[i].pos.z - site.z) > 260) continue;
        if (S->nodes[i].body != PHYS_NONE) phys_remove(S->phys, S->nodes[i].body);
        S->nodes[i] = (node_state){ .hp = 0, .respawn = 1e8f, .body = PHYS_NONE, .gone = 1 };
    }
    for (int w = 0; w < count; w++) put_player(S, (u32)w, site.x + 60 + 3 * (float)w, site.z + 60);
    tick(S, &D);
    return v3_add(site, v3(0, 0.1f, 0));
}
static void run(int ticks) { for (int i = 0; i < ticks; i++) tick(S, &D); }
static void face(u32 who, vec3 at) {
    const vec3 to = v3_sub(at, player_eye(S, who));
    D.in[who].yaw = atan2f(-to.x, -to.z);
    D.in[who].pitch = atan2f(to.y, hypotf(to.x, to.z));
}
/* Stands there and looks at that for long enough that the server knows */
static void stand(u32 who, vec3 at, vec3 look) {
    S->players[who].body.pos = at;
    S->players[who].body.vel = v3(0, 0, 0);
    face(who, look);
    run(2);
}
static void at_piece(u32 who, u32 index, float dx, float dz) {
    const vec3 p = S->pieces[index].pos;
    stand(who, v3(p.x + dx, p.y + 0.05f, p.z + dz), piece_center(S, index));
}
/* As the host would put it there for the player who stands next to it: no claims, no limits. It is that player's */
static u32 put(u32 who, const char *id, vec3 pos, float yaw) {
    S->players[who].body.pos = v3_add(pos, v3(2.4f, 0.05f, 2.4f));
    S->players[who].body.vel = v3(0, 0, 0);
    order(&D, who, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .yaw = yaw, .slots = NO_SLOTS });
    tick(S, &D);
    u32 index = NONE32;
    if (!saw(S, EV_PIECE_PLACED, who, &index)) printf("  %s not put: %s\n", id, told(S, who));
    return index;
}
/* One order, one tick. What it was refused for, with the class checked against the reason: REFUSE_NONE if it went through */
static refusal_reason try(u32 who, sim_cmd c) {
    int unset = 1;
    for (int k = 0; k < 6; k++) unset &= !c.slots[k];
    for (int k = 0; k < 6 && unset; k++) c.slots[k] = NONE16;
    order(&D, who, c);
    tick(S, &D);
    refusal_reason why = REFUSE_NONE;
    for (int i = 0; i < S->refusal_count; i++) {
        if (S->refusals[i].who != who) continue;
        why = (refusal_reason)S->refusals[i].reason;
        CHECK(S->refusals[i].late == (why >= REFUSE_FIRST_LATE), "reason %d is listed as %s", why, S->refusals[i].late ? "late" : "early");
    }
    return why;
}
static refusal_reason crewdo(u32 who, crew_act act, u32 about, const char *name) {
    sim_cmd c = { .kind = CMD_CREW, .a = act, .b = about < MAX_PLAYERS ? person_of(S, about) : about };
    if (name) snprintf(c.text, sizeof c.text, "%s", name);
    return try(who, c);
}
static refusal_reason use(u32 who, u32 index) { return try(who, (sim_cmd){ .kind = CMD_USE_PIECE, .a = index }); }
static refusal_reason lock(u32 who, u32 index, lock_kind k) { return try(who, (sim_cmd){ .kind = CMD_LOCK, .a = index, .b = k }); }
static const crew *crew_of(u32 who) { const u32 p = person_of(S, who); return p < MAX_PEOPLE && S->people[p].crew ? &S->crews[S->people[p].crew - 1] : 0; }
static int news(u32 to, crew_news what) {
    for (int i = 0; i < S->event_count; i++) if (S->events[i].kind == EV_CREW && S->events[i].to == to && S->events[i].id == what) return 1;
    return 0;
}
static int said(u32 who, const char *text) { return !strcmp(told(S, who), text); }
static void pair(u32 a, u32 b, const char *name) { crew_up(S, &D, name, (const u32[]){ a, b }, 2); }
static void give(u32 who, const char *id, int count) { player_give(S, who, stack_make(&C, item_of(id), count, 50)); }
static int has(u32 who, const char *id) { return slots_count(S->players[who].bag, BAG_SLOTS, item_of(id)); }

/* The house everything is tried at: two floors side by side, a wall and a doorway with its door on the far edge, and on
 * the floor a chest, a workbench and a bedroll. All of it is the builder's. */
typedef struct home { vec3 at; u32 floor, floor2, wall, frame, door, chest, bench, bed; } home;
static home house(u32 who, vec3 at) {
    home h = { .at = at };
    h.floor = put(who, "foundation_wood", at, 0);
    h.floor2 = put(who, "foundation_wood", v3_add(at, v3(3, 0, 0)), 0);
    h.wall = put(who, "wall_wood", v3_add(at, v3(0, 0, -1.5f)), 0);
    h.frame = put(who, "doorway_wood", v3_add(at, v3(3, 0, -1.5f)), 0);
    h.door = put(who, "door_wood", v3_add(at, v3(3, 0, -1.5f)), 0);
    h.chest = put(who, "chest_wood", v3_add(at, v3(-0.8f, 0, 0.9f)), 0);
    h.bench = put(who, "workbench", v3_add(at, v3(3.6f, 0, 0.9f)), 0);
    h.bed = put(who, "bed_roll", v3_add(at, v3(1.4f, 0, 0.9f)), 0);
    CHECK(h.floor != NONE32 && h.floor2 != NONE32 && h.wall != NONE32 && h.frame != NONE32 && h.door != NONE32 && h.chest != NONE32 && h.bench != NONE32 && h.bed != NONE32,
          "the house: %u %u %u %u %u %u %u %u", h.floor, h.floor2, h.wall, h.frame, h.door, h.chest, h.bench, h.bed);
    return h;
}
/* From the middle of the house, by its frame: an open leaf is out of the way and hard to point at */
static refusal_reason door(u32 who, const home *h) {
    stand(who, v3_add(h->at, v3(1.5f, 0.05f, -0.4f)), piece_center(S, h->frame));
    return try(who, (sim_cmd){ .kind = CMD_USE_PIECE, .a = h->frame });
}
/* In the middle of the house, looking at that piece */
static void inside(u32 who, const home *h, u32 index) { stand(who, v3_add(h->at, v3(1.5f, 0.05f, -0.4f)), piece_center(S, index)); }

/* --- names --- */

static void test_names(void) {
    char out[NAME_SIZE];
    CHECK(sim_name_clean(out, "  Ada \t  Lovelace  ", 64) == 12 && !strcmp(out, "Ada Lovelace"), "'%s'", out);
    CHECK(sim_name_clean(out, "\x01\x1b[31mRed\nAlert\r", 64) == 12 && !strcmp(out, "[31mRedAlert"), "'%s'", out);       /* no line of its own, no colours */
    CHECK(sim_name_clean(out, "Zo\xc3\xab \xe2\x80\xae" "live", 64) == 7 && !strcmp(out, "Zo live"), "'%s'", out);      /* nothing that reads backwards */
    CHECK(sim_name_clean(out, "0123456789012345678901234567890123456789", 64) == NAME_SIZE - 1 && strlen(out) == NAME_SIZE - 1);
    CHECK(sim_name_clean(out, "aaaaaaaaaaaaaaaaaaaaaa  b", 64) == 22 && out[21] == 'a' && !out[22], "a name does not end in a blank: '%s'", out);
    const char raw[4] = { 'a', 'b', 'c', 'd' };                                  /* no end in sight */
    CHECK(sim_name_clean(out, raw, sizeof raw) == 4 && !strcmp(out, "abcd"));
    CHECK(sim_name_clean(out, 0, 0) == 0 && !out[0] && sim_name_clean(out, " \t ", 3) == 0 && !out[0]);
    for (int i = 0; i < NAME_SIZE; i++) CHECK(out[i] == 0);                      /* nothing of an older name behind the end */
    printf("  names are plain letters, one blank at a time, %d at most\n", NAME_SIZE - 1);
}

/* --- crews --- */

static void test_crews(void) {
    world(20, 31);
    /* Founding */
    CHECK(crewdo(0, CREW_CREATE, 0, "ab") == REFUSE_NONE && !crew_of(0) && strstr(told(S, 0), "3 to"), "%s", told(S, 0));
    CHECK(crewdo(0, CREW_CREATE, 0, "  Night \x07  Shift ") == REFUSE_NONE && crew_of(0) && !strcmp(crew_of(0)->name, "Night Shift") && news(0, CREW_FOUNDED), "%s", told(S, 0));
    CHECK(crew_of(0) && crew_of(0)->founder == person_of(S, 0) && crew_of(0)->count == 1);
    crewdo(1, CREW_CREATE, 0, "night shift");
    CHECK(!crew_of(1) && said(1, "That name is taken"), "%s", told(S, 1));
    crewdo(0, CREW_CREATE, 0, "Second");
    CHECK(said(0, "You are in a crew"));
    /* Asking and saying yes */
    crewdo(1, CREW_INVITE, 2, 0);
    CHECK(said(1, "Only the founder invites") && !S->people[person_of(S, 2)].invite);
    crewdo(0, CREW_INVITE, 1, 0);
    CHECK(news(1, CREW_INVITED) && S->people[person_of(S, 1)].invite && !crew_of(1));
    for (int i = 0; i < S->event_count; i++) if (S->events[i].kind == EV_CREW) CHECK(S->events[i].to == 1 && !strcmp(S->events[i].text, "Night Shift"), "an invitation names the crew and goes to one: %s", S->events[i].text);
    crewdo(1, CREW_ACCEPT, 0, 0);
    CHECK(crew_of(1) == crew_of(0) && crew_of(0)->count == 2 && news(0, CREW_JOINED) && news(1, CREW_JOINED) && !news(2, CREW_JOINED));
    CHECK(friends(S, person_of(S, 0), person_of(S, 1)) && !friends(S, person_of(S, 0), person_of(S, 2)));
    crewdo(0, CREW_INVITE, 1, 0);
    CHECK(said(0, "Already in your crew"));
    crewdo(1, CREW_INVITE, 2, 0);
    CHECK(said(1, "Only the founder invites"));
    crewdo(0, CREW_INVITE, 0, 0);
    CHECK(said(0, "They are not here"));
    /* An invitation is good for two minutes */
    crewdo(0, CREW_INVITE, 2, 0);
    S->tick += 2 * MINUTE;
    crewdo(2, CREW_ACCEPT, 0, 0);
    CHECK(!crew_of(2) && said(2, "No invitation"), "%s", told(S, 2));
    /* One at a time, and no asking again and again */
    crewdo(3, CREW_CREATE, 0, "Other");
    crewdo(0, CREW_INVITE, 2, 0);
    crewdo(3, CREW_INVITE, 2, 0);
    CHECK(said(3, "They are thinking about another invitation") && S->people[person_of(S, 2)].invite == S->people[person_of(S, 0)].crew);
    crewdo(2, CREW_DECLINE, 0, 0);
    crewdo(3, CREW_INVITE, 2, 0);
    CHECK(said(3, "They were asked a moment ago") && !S->people[person_of(S, 2)].invite, "%s", told(S, 3));
    run(10 * SECOND);
    crewdo(3, CREW_INVITE, 2, 0);
    crewdo(2, CREW_ACCEPT, 0, 0);
    CHECK(crew_of(2) == crew_of(3) && crew_of(2) != crew_of(0));
    /* Nobody hops between crews faster than every ten seconds */
    crewdo(2, CREW_LEAVE, 0, 0);
    CHECK(crew_of(2) && said(2, "Wait a moment"));
    run(10 * SECOND);
    crewdo(2, CREW_LEAVE, 0, 0);
    CHECK(!crew_of(2) && crew_of(3) && crew_of(3)->count == 1 && news(3, CREW_LEFT) && news(2, CREW_LEFT));
    crewdo(2, CREW_CREATE, 0, "Loner");
    CHECK(!crew_of(2) && said(2, "Wait a moment"));

    /* Sixteen and no more; two who say yes to the last place in one tick */
    for (u32 w = 4; w < 17; w++) { crewdo(0, CREW_INVITE, w, 0); crewdo(w, CREW_ACCEPT, 0, 0); }
    CHECK(crew_of(0)->count == CREW_SIZE - 1, "%d in the crew", crew_of(0)->count);
    crewdo(0, CREW_INVITE, 17, 0); crewdo(0, CREW_INVITE, 18, 0);
    order(&D, 18, (sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT, .slots = NO_SLOTS });
    order(&D, 17, (sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT, .slots = NO_SLOTS });
    tick(S, &D);
    CHECK(crew_of(0)->count == CREW_SIZE && crew_of(18) == crew_of(0) && !crew_of(17) && said(17, "That crew is full"), "the last place: %d members, %s", crew_of(0)->count, told(S, 17));
    crewdo(0, CREW_INVITE, 19, 0);
    CHECK(said(0, "Your crew is full") && !S->people[person_of(S, 19)].invite);

    /* Removing and handing over are the founder's */
    crewdo(1, CREW_REMOVE, 4, 0);
    CHECK(said(1, "Only the founder removes somebody") && crew_of(4) == crew_of(0));
    crewdo(0, CREW_REMOVE, 19, 0);
    CHECK(said(0, "Not in your crew"));
    crewdo(0, CREW_REMOVE, 4, 0);
    CHECK(!crew_of(4) && crew_of(0)->count == CREW_SIZE - 1 && news(4, CREW_REMOVED) && news(1, CREW_REMOVED) && !news(19, CREW_REMOVED));
    for (int k = 0; k < crew_of(0)->count; k++) CHECK(crew_of(0)->member[k] != person_of(S, 4));
    crewdo(1, CREW_HAND_OVER, 1, 0);
    CHECK(said(1, "Only the founder hands the crew over") && crew_of(0)->founder == person_of(S, 0));
    crewdo(0, CREW_HAND_OVER, 19, 0);
    CHECK(crew_of(0)->founder == person_of(S, 0));
    crewdo(0, CREW_HAND_OVER, 5, 0);
    CHECK(crew_of(0)->founder == person_of(S, 5) && news(1, CREW_FOUNDER));
    crewdo(0, CREW_INVITE, 19, 0);
    CHECK(said(0, "Only the founder invites"));
    /* A founder who never comes back does not hold the crew for ever */
    sim_player_leave(S, 5);
    crewdo(6, CREW_HAND_OVER, 6, 0);
    CHECK(crew_of(0)->founder == person_of(S, 5), "away for a moment is no reason");
    S->tick += 14 * DAY;
    crewdo(6, CREW_HAND_OVER, 7, 0);
    CHECK(crew_of(0)->founder == person_of(S, 5), "a member takes it for themselves, not for a friend");
    crewdo(6, CREW_HAND_OVER, 6, 0);
    CHECK(crew_of(0)->founder == person_of(S, 6));
    /* The founder goes: whoever has been in it longest leads. The last one goes: the crew is no more, its name is free */
    const u32 next = crew_of(0)->member[0] == person_of(S, 6) ? crew_of(0)->member[1] : crew_of(0)->member[0];
    crewdo(6, CREW_LEAVE, 0, 0);
    CHECK(!crew_of(6) && crew_of(0)->founder == next && next == person_of(S, 0), "the eldest leads: %u", crew_of(0)->founder);
    const u16 slot = S->people[person_of(S, 3)].crew;
    crewdo(3, CREW_INVITE, 19, 0);
    CHECK(S->people[person_of(S, 19)].invite == slot);
    crewdo(3, CREW_LEAVE, 0, 0);
    CHECK(!crew_of(3) && !S->crews[slot - 1].used && news(3, CREW_LEFT));
    crewdo(4, CREW_CREATE, 0, "OTHER");
    CHECK(crew_of(4) && S->people[person_of(S, 4)].crew == slot, "the name and the place are free again: %s", told(S, 4));
    crewdo(19, CREW_ACCEPT, 0, 0);
    CHECK(!crew_of(19) && said(19, "No invitation"), "an invitation to a crew that is gone is none to the next one");
    /* Orders that mean nothing */
    CHECK(crewdo(1, CREW_ACTS, 0, 0) == REFUSE_INDEX && crewdo(1, CREW_INVITE, MAX_PEOPLE, 0) == REFUSE_INDEX && crewdo(1, CREW_REMOVE, MAX_PEOPLE - 1, 0) == REFUSE_GONE);
    sim_destroy(S);
    printf("  crews: founded, asked, joined, full at %d, left, removed, handed over, taken over after 14 days, ended\n", CREW_SIZE);
}

/* --- locks and rights --- */

static refusal_reason take_apart(u32 who, u32 index) { return try(who, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = index }); }

static void test_rights(void) {
    const vec3 at = world(4, 32);
    const home h = house(0, at);
    const u32 owner = person_of(S, 0), chest_dev = S->pieces[h.chest].device, bench_dev = S->pieces[h.bench].device, crate = S->devices[chest_dev].container;
    const vec3 before_door = v3_add(at, v3(3, 0.05f, -3.5f)), before_wall = v3_add(at, v3(0, 0.05f, -3.5f));
    CHECK(S->pieces[h.wall].owner == owner && base_holder(S, S->pieces[h.wall].base) == owner && S->pieces[h.chest].base == S->pieces[h.wall].base);
    CHECK(S->pieces[h.bed].lock == LOCK_PRIVATE && S->pieces[h.door].lock == LOCK_CREW && S->pieces[h.chest].lock == LOCK_CREW, "a bed is private, the rest the crew's");
    CHECK(S->people[owner].pieces == 8 && S->people[owner].devices == 3, "%u pieces, %u devices counted", S->people[owner].pieces, S->people[owner].devices);

    /* Right after it was built a refusal is no evidence: the number of a piece may have been another's a moment ago */
    stand(1, before_wall, piece_center(S, h.wall));
    CHECK(take_apart(1, h.wall) == REFUSE_LOCKED && S->pieces[h.wall].used && said(1, "This is not yours"), "%s", told(S, 1));
    run(5 * SECOND);

    /* A stranger at the door: it is locked, and trying it is held against nobody */
    stand(1, before_door, piece_center(S, h.door));
    CHECK(use(1, h.door) == REFUSE_LOCKED && !S->pieces[h.door].open && said(1, "Locked"), "%s", told(S, 1));
    CHECK(use(1, h.frame) == REFUSE_LOCKED && !S->pieces[h.door].open, "the frame is no way around its door");
    CHECK(try(1, (sim_cmd){ .kind = CMD_INTERACT }) == REFUSE_LOCKED && !S->pieces[h.door].open, "nor is the key that uses what one looks at: %s", told(S, 1));
    /* Changing what is another's is what no correct client offers */
    stand(1, before_wall, piece_center(S, h.wall));
    CHECK(take_apart(1, h.wall) == REFUSE_NOT_YOURS && S->pieces[h.wall].used && said(1, "This is not yours"), "%s", told(S, 1));
    CHECK(try(1, (sim_cmd){ .kind = CMD_UPGRADE_PIECE, .a = h.wall }) == REFUSE_NOT_YOURS && S->pieces[h.wall].def == piece_of("wall_wood"));
    CHECK(lock(1, h.wall, LOCK_ALL) == REFUSE_NOT_YOURS && S->pieces[h.wall].lock == LOCK_CREW);
    S->pieces[h.wall].hp *= 0.5f;                /* but mending it is a gift */
    CHECK(try(1, (sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = h.wall }) == REFUSE_NONE && S->pieces[h.wall].hp == C.pieces[S->pieces[h.wall].def].hp);
    /* Inside (the test puts them there): crate, bench and bed are locked, the wiring is not theirs */
    inside(1, &h, h.chest);
    CHECK(use(1, h.chest) == REFUSE_LOCKED && S->players[1].open_container == NONE32);
    CHECK(try(1, (sim_cmd){ .kind = CMD_SET_FILTER, .a = chest_dev, .b = NONE16 }) == REFUSE_NOT_YOURS && try(1, (sim_cmd){ .kind = CMD_UNLINK, .a = chest_dev }) == REFUSE_NOT_YOURS);
    CHECK(try(1, (sim_cmd){ .kind = CMD_LINK, .a = bench_dev, .b = chest_dev, .n = LINK_ITEM }) == REFUSE_NOT_YOURS && !saw(S, EV_LINKED, NOBODY, 0));
    inside(1, &h, h.bench);
    CHECK(use(1, h.bench) == REFUSE_LOCKED && S->players[1].open_device == NONE32);
    CHECK(try(1, (sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .a = bench_dev }) == REFUSE_LOCKED);
    CHECK(try(1, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)content_find_recipe(&C, "charcoal_tablet"), .b = bench_dev, .n = 1, .slots = NO_SLOTS }) == REFUSE_LOCKED && !S->devices[bench_dev].queue[0].count);
    inside(1, &h, h.bed);
    CHECK(use(1, h.bed) == REFUSE_LOCKED && S->players[1].bed_piece == NONE32);

    /* The owner unlocks the crate for everybody. For five seconds after any such change a refusal counts as delay */
    inside(0, &h, h.chest);
    CHECK(lock(0, h.chest, LOCK_ALL) == REFUSE_NONE && S->pieces[h.chest].lock == LOCK_ALL && saw(S, EV_LOCK, 0, 0));
    inside(1, &h, h.chest);
    CHECK(take_apart(1, h.chest) == REFUSE_LOCKED && S->pieces[h.chest].used, "a lock just changed");
    run(5 * SECOND);
    CHECK(take_apart(1, h.chest) == REFUSE_NOT_YOURS && S->pieces[h.chest].used, "open to all is not theirs to take apart");
    S->containers[crate].slot[0] = stack_make(&C, item_of("plank"), 5, 50);
    const int had = has(1, "plank");
    CHECK(use(1, h.chest) == REFUSE_NONE && S->players[1].open_container == crate);
    CHECK(try(1, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_NONE && has(1, "plank") == had + 5, "an unlocked crate is for everybody");
    CHECK(try(1, (sim_cmd){ .kind = CMD_SET_FILTER, .a = chest_dev, .b = NONE16 }) == REFUSE_NOT_YOURS && lock(1, h.chest, LOCK_PRIVATE) == REFUSE_NOT_YOURS && S->pieces[h.chest].lock == LOCK_ALL);
    /* Locked again while the stranger has it open: the hand that was in it gets nothing more, and the lid is shut */
    S->containers[crate].slot[1] = stack_make(&C, item_of("plank"), 5, 50);
    order(&D, 0, (sim_cmd){ .kind = CMD_LOCK, .a = h.chest, .b = LOCK_CREW, .slots = NO_SLOTS });
    CHECK(try(1, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 201 }) == REFUSE_LOCKED && has(1, "plank") == had + 5 && S->players[1].open_container == NONE32, "locked in the same tick: %d planks", has(1, "plank"));
    /* The other way round in one tick: first come, first served */
    CHECK(lock(0, h.chest, LOCK_ALL) == REFUSE_NONE && use(1, h.chest) == REFUSE_NONE);
    order(&D, 1, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 201, .slots = NO_SLOTS });
    CHECK(lock(0, h.chest, LOCK_CREW) == REFUSE_NONE && has(1, "plank") == had + 10 && S->refusal_count == 0);
    run(2);
    CHECK(S->players[1].open_container == NONE32, "and then it shuts in front of them");

    /* A door for everybody */
    inside(0, &h, h.door);
    CHECK(lock(0, h.door, LOCK_ALL) == REFUSE_NONE);
    stand(1, before_door, piece_center(S, h.door));
    CHECK(use(1, h.door) == REFUSE_NONE && S->pieces[h.door].open && use(1, h.door) == REFUSE_NONE && !S->pieces[h.door].open);
    CHECK(lock(0, h.door, LOCK_CREW) == REFUSE_NONE);
    run(5 * SECOND);

    /* A crew: doors, crates and benches are shared, and so is building. Not what is private, and not the locks */
    pair(0, 1, "Home");
    CHECK(use(1, h.door) == REFUSE_NONE && S->pieces[h.door].open && use(1, h.door) == REFUSE_NONE && !S->pieces[h.door].open);
    inside(1, &h, h.chest);
    CHECK(use(1, h.chest) == REFUSE_NONE && S->players[1].open_container == crate);
    try(1, (sim_cmd){ .kind = CMD_CLOSE });
    CHECK(try(1, (sim_cmd){ .kind = CMD_SET_FILTER, .a = chest_dev, .b = NONE16 }) == REFUSE_NONE);
    inside(1, &h, h.bed);
    CHECK(use(1, h.bed) == REFUSE_LOCKED && S->players[1].bed_piece == NONE32, "a bed is not shared unasked");
    run(5 * SECOND);
    CHECK(lock(1, h.door, LOCK_PRIVATE) == REFUSE_NOT_YOURS && S->pieces[h.door].lock == LOCK_CREW, "locks are the owner's");
    inside(0, &h, h.chest);
    CHECK(lock(0, h.chest, LOCK_PRIVATE) == REFUSE_NONE);
    run(5 * SECOND);
    inside(1, &h, h.chest);
    CHECK(use(1, h.chest) == REFUSE_LOCKED && take_apart(1, h.chest) == REFUSE_NOT_YOURS && S->pieces[h.chest].used, "private is private from the crew");
    stand(1, before_wall, piece_center(S, h.wall));
    CHECK(take_apart(1, h.wall) == REFUSE_NONE && !S->pieces[h.wall].used, "a crew mate takes a wall down");
    CHECK(S->people[owner].pieces == 7, "%u pieces counted after one went", S->people[owner].pieces);

    /* The bed, by permission; and the owner gets it back */
    inside(0, &h, h.bed);
    CHECK(lock(0, h.bed, LOCK_CREW) == REFUSE_NONE);
    inside(1, &h, h.bed);
    CHECK(use(1, h.bed) == REFUSE_NONE && S->players[1].bed_piece == h.bed && S->devices[S->pieces[h.bed].device].user == person_of(S, 1) + 1, "%s", told(S, 1));
    inside(2, &h, h.bed);
    CHECK(use(2, h.bed) == REFUSE_LOCKED && S->players[2].bed_piece == NONE32);
    inside(0, &h, h.bed);
    CHECK(use(0, h.bed) == REFUSE_NONE && S->players[0].bed_piece == h.bed && S->players[1].bed_piece == NONE32 && v3_dist(S->players[1].spawn, S->pieces[h.bed].pos) > 50, "the owner sleeps in their own bed");
    inside(1, &h, h.bed);
    use(1, h.bed);
    CHECK(S->players[1].bed_piece == NONE32 && said(1, "Somebody else sleeps here"));
    /* Let into a bed and locked out of it again: no waking up in there */
    S->players[0].bed_piece = NONE32; S->devices[S->pieces[h.bed].device].user = 0;
    CHECK(use(1, h.bed) == REFUSE_NONE && S->players[1].bed_piece == h.bed);
    inside(0, &h, h.bed);
    CHECK(lock(0, h.bed, LOCK_PRIVATE) == REFUSE_NONE && S->players[1].bed_piece == NONE32 && !S->devices[S->pieces[h.bed].device].user);

    /* Nobody's: the world's own and ruins are for whoever comes */
    S->pieces[h.floor2].owner = NOBODY;
    inside(2, &h, h.floor2);
    CHECK(sim_may(S, 2, h.floor2, RIGHT_CHANGE) && sim_may(S, 2, h.door, RIGHT_USE) == 0 && lock(2, h.floor2, LOCK_ALL) == REFUSE_NONE && said(2, "This is nobody's"));
    /* The host's console asks nobody */
    order(&D, 2, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .trusted = 1, .a = h.chest, .slots = NO_SLOTS });
    tick(S, &D);
    CHECK(!S->pieces[h.chest].used && S->refusal_count == 0);
    /* A game alone knows none of this */
    sim *alone = world_flat(3);
    CHECK(sim_may(alone, 0, 0, RIGHT_CHANGE) && sim_may(alone, 0, 70000, RIGHT_LOCK) && sim_may_open(alone, 0, 5) && !claim_problem(alone, 0, alone->layout->pois[0].pos, 0) && station_user(alone, 0) == NOBODY);
    static driver d;
    d = (driver){ 0 };
    order(&d, 0, (sim_cmd){ .kind = CMD_CREW, .a = CREW_CREATE, .text = "Alone", .slots = NO_SLOTS });
    order(&d, 0, (sim_cmd){ .kind = CMD_LOCK, .slots = NO_SLOTS });
    order(&d, 0, (sim_cmd){ .kind = CMD_UNSTUCK, .slots = NO_SLOTS });
    tick(alone, &d);
    CHECK(alone->refusal_count == 3 && alone->refusals[0].reason == REFUSE_VALUE && alone->refusals[2].reason == REFUSE_VALUE && !alone->crews[0].used);
    sim_destroy(alone);
    sim_destroy(S);
    printf("  locks: a stranger finds it locked (no offence) and may not change it (an offence, but for 5 s after rights moved); a crew shares all but beds and locks\n");
}

/* --- parting --- */

static void join_crew(u32 founder, u32 who) { crewdo(founder, CREW_INVITE, who, 0); crewdo(who, CREW_ACCEPT, 0, 0); CHECK(crew_of(who) && crew_of(who) == crew_of(founder), "player %u joins: %s", who, told(S, who)); }

static void test_parting(void) {
    const vec3 at = world(5, 33);
    const home h = house(0, at);
    pair(0, 1, "Hosts");
    /* The member builds in the founder's base: a floor, a crate with something in it, a bed. And has a hut of their own
     * far away, in which the founder put a crate */
    const u32 floor3 = put(1, "foundation_wood", v3_add(at, v3(6, 0, 0)), 0), crate3 = put(1, "chest_wood", v3_add(at, v3(6, 0, 0.6f)), 0), bed3 = put(1, "bed_roll", v3_add(at, v3(6.6f, 0, -0.8f)), 0);
    const vec3 far = v3_add(at, v3(80, 0, 0));
    const u32 hut = put(1, "foundation_wood", far, 0), hut_frame = put(1, "doorway_wood", v3_add(far, v3(0, 0, -1.5f)), 0), hut_door = put(1, "door_wood", v3_add(far, v3(0, 0, -1.5f)), 0);
    const u32 guest = put(0, "chest_wood", v3_add(far, v3(0, 0, 0.6f)), 0);
    CHECK(floor3 != NONE32 && crate3 != NONE32 && bed3 != NONE32 && hut != NONE32 && hut_frame != NONE32 && hut_door != NONE32 && guest != NONE32);
    const u32 a = person_of(S, 0), b = person_of(S, 1);
    CHECK(S->pieces[floor3].owner == b && S->pieces[floor3].base == S->pieces[h.floor].base && base_holder(S, S->pieces[hut].base) == b && S->pieces[guest].owner == a, "who built what where");
    S->containers[S->devices[S->pieces[crate3].device].container].slot[0] = stack_make(&C, item_of("plank"), 7, 50);
    at_piece(1, bed3, -0.9f, 0.3f);
    CHECK(use(1, bed3) == REFUSE_NONE && S->players[1].bed_piece == bed3, "%s", told(S, 1));
    /* A cable between the two, as long as they are friends */
    const u16 dev_a = S->pieces[h.bench].device, dev_b = S->pieces[bed3].device, dev_c = S->pieces[crate3].device;
    S->links[0] = (link){ .used = 1, .kind = LINK_ITEM, .a = S->pieces[guest].device, .b = dev_c };
    S->links[1] = (link){ .used = 1, .kind = LINK_ITEM, .a = dev_a, .b = dev_c };
    S->link_top = 2;
    (void)dev_b;
    run(10 * SECOND);

    /* The member opens the door and leaves the crew while it stands open */
    CHECK(door(1, &h) == REFUSE_NONE && S->pieces[h.door].open);
    CHECK(crewdo(1, CREW_LEAVE, 0, 0) == REFUSE_NONE && !crew_of(1) && !S->rights_dirty);
    CHECK(S->pieces[h.door].open, "the door stays as it was");
    /* What they built in the founder's base is the founder's from this tick on; what the founder put in theirs is theirs */
    CHECK(S->pieces[floor3].owner == a && S->pieces[crate3].owner == a && S->pieces[bed3].owner == a && S->pieces[guest].owner == b && S->pieces[hut].owner == b, "owners after parting: %u %u %u, %u", S->pieces[floor3].owner, S->pieces[crate3].owner, S->pieces[bed3].owner, S->pieces[guest].owner);
    CHECK(S->people[a].pieces == 11 && S->people[b].pieces == 4 && S->people[a].devices == 5 && S->people[b].devices == 1, "counted again: %u and %u pieces, %u and %u devices", S->people[a].pieces, S->people[b].pieces, S->people[a].devices, S->people[b].devices);
    CHECK(S->players[1].bed_piece == NONE32 && !S->devices[dev_b].user && v3_dist(S->players[1].spawn, S->pieces[bed3].pos) > 50, "no waking up in a house that is not theirs any more");
    CHECK(!S->links[0].used && S->links[1].used, "the cable between the two is cut, the one inside the base stays");
    /* For a minute they still get out through the crew's doors, and the crew out through theirs. Nothing else */
    { const refusal_reason r1 = door(1, &h); const int o1 = S->pieces[h.door].open; const refusal_reason r2 = door(1, &h);
      CHECK(r1 == REFUSE_NONE && !o1 && r2 == REFUSE_NONE && S->pieces[h.door].open, "the way out: %d %d %d %d %s", r1, o1, r2, S->pieces[h.door].open, told(S, 1)); }
    at_piece(1, crate3, -1.2f, -0.5f);
    CHECK(use(1, crate3) == REFUSE_LOCKED && take_apart(1, crate3) == REFUSE_LOCKED && S->pieces[crate3].used, "what they left is not theirs, and it is too soon to call the try cheating");
    at_piece(0, hut_door, 0, -2);
    CHECK(use(0, hut_door) == REFUSE_NONE && S->pieces[hut_door].open, "the other way round");
    at_piece(0, guest, 0.3f, -1.2f);
    CHECK(use(0, guest) == REFUSE_LOCKED);
    run(60 * SECOND);
    CHECK(door(1, &h) == REFUSE_LOCKED && S->pieces[h.door].open && said(1, "Locked"), "after a minute the door is a stranger's door: %s", told(S, 1));
    inside(1, &h, h.wall);
    CHECK(take_apart(1, h.wall) == REFUSE_NOT_YOURS);
    at_piece(0, hut_door, 0, -2);
    CHECK(use(0, hut_door) == REFUSE_LOCKED);

    /* Somebody is removed while they stand inside with a crate open */
    join_crew(0, 2);
    const u32 crate_dev = S->pieces[h.chest].device, box_ = S->devices[crate_dev].container;
    S->containers[box_].slot[0] = stack_make(&C, item_of("plank"), 9, 50);
    if (S->pieces[h.door].open) door(0, &h);
    CHECK(!S->pieces[h.door].open);
    inside(2, &h, h.chest);
    CHECK(use(2, h.chest) == REFUSE_NONE && S->players[2].open_container == box_);
    const int had = has(2, "plank");
    /* In the tick of the removal the hand in the crate comes later than the founder's word */
    order(&D, 0, (sim_cmd){ .kind = CMD_CREW, .a = CREW_REMOVE, .b = person_of(S, 2), .slots = NO_SLOTS });
    CHECK(try(2, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_LOCKED && has(2, "plank") == had && !crew_of(2) && news(2, CREW_REMOVED));
    CHECK(S->players[2].open_container == NONE32 && S->players[2].open_device == NONE32, "the lid shuts in front of them");
    CHECK(try(2, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_NOT_OPEN && use(2, h.chest) == REFUSE_LOCKED && take_apart(2, h.wall) == REFUSE_LOCKED);
    CHECK(door(2, &h) == REFUSE_NONE && S->pieces[h.door].open && door(2, &h) == REFUSE_NONE && !S->pieces[h.door].open, "they can walk out");
    run(60 * SECOND);
    CHECK(door(2, &h) == REFUSE_LOCKED && !S->pieces[h.door].open, "or stay and be locked in");
    inside(2, &h, h.wall);
    CHECK(take_apart(2, h.wall) == REFUSE_NOT_YOURS);

    /* The way out of every trap: to the shore with what one carries. Not at once, not moving, not from a fight, not often */
    give(2, "plank", 3);
    player kept = S->players[2];
    const vec3 shore = S->layout->pois[0].pos;
    S->players[2].fight_until = S->tick + 5 * SECOND;
    try(2, (sim_cmd){ .kind = CMD_UNSTUCK });
    CHECK(said(2, "Not during a fight") && !S->players[2].unstuck_at);
    run(5 * SECOND);
    CHECK(try(2, (sim_cmd){ .kind = CMD_UNSTUCK }) == REFUSE_NONE && S->players[2].unstuck_at, "%s", told(S, 2));
    run(14 * SECOND);
    CHECK(v3_dist(S->players[2].body.pos, kept.body.pos) < 1, "not before fifteen seconds");
    run(2 * SECOND);
    CHECK(hypotf(S->players[2].body.pos.x - shore.x, S->players[2].body.pos.z - shore.z) < 45 && !memcmp(S->players[2].bag, kept.bag, sizeof kept.bag), "at the shore with all they had: %.0f m from it", (double)v3_dist(S->players[2].body.pos, shore));
    try(2, (sim_cmd){ .kind = CMD_UNSTUCK });
    CHECK(strstr(told(S, 2), "Again in") && !S->players[2].unstuck_at, "%s", told(S, 2));
    const vec3 field = v3_add(at, v3(0, 0.05f, 40));
    stand(3, field, v3_add(field, v3(0, 1, -5)));
    try(3, (sim_cmd){ .kind = CMD_UNSTUCK });
    D.in[3].move_z = -1;
    run(3 * SECOND);
    D.in[3].move_z = 0;
    int heard = 0;
    for (int i = 0; i < 13 * SECOND; i++) { tick(S, &D); heard |= strstr(told(S, 3), "You moved") != 0; }
    CHECK(v3_dist(S->players[3].body.pos, field) > 1 && v3_dist(S->players[3].body.pos, field) < 40 && heard && !S->people[person_of(S, 3)].unstuck, "who walks on stays: %.1f m, '%s'", (double)v3_dist(S->players[3].body.pos, field), told(S, 3));

    /* The founder leaves their own crew: the house stays theirs, with what the others built in it */
    join_crew(0, 4);
    const u32 extra = put(4, "foundation_wood", v3_add(at, v3(0, 0, 3)), 0);
    CHECK(extra != NONE32 && S->pieces[extra].owner == person_of(S, 4) && S->pieces[extra].base == S->pieces[h.floor].base);
    run(10 * SECOND);
    CHECK(crewdo(0, CREW_LEAVE, 0, 0) == REFUSE_NONE && !crew_of(0) && crew_of(4) && crew_of(4)->founder == person_of(S, 4) && S->pieces[extra].owner == a);
    sim_destroy(S);
    printf("  parting: what one built in another's base stays there, cables are cut, a minute to walk out, then the door is a stranger's; unstuck gets anybody out\n");
}

/* --- two people in one tick --- */

static void test_same_tick(void) {
    const vec3 at = world(4, 34);
    /* Free ground and two who want it: the first founds a base there, the second is on somebody's ground */
    const vec3 spot = v3_add(at, v3(0, -0.1f, 0));
    stand(0, v3_add(spot, v3(-1, 0, 3)), spot); stand(1, v3_add(spot, v3(4, 0, 3)), v3_add(spot, v3(3, 0, 0)));
    stand(0, v3_add(spot, v3(-1, 0, 3)), spot);
    order(&D, 1, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("foundation_wood"), .pos = v3_add(at, v3(3, 0, 0)), .slots = NO_SLOTS });
    order(&D, 0, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("foundation_wood"), .pos = at, .slots = NO_SLOTS });
    tick(S, &D);
    u32 first = NONE32, second = NONE32;
    CHECK(saw(S, EV_PIECE_PLACED, 1, &first) && !saw(S, EV_PIECE_PLACED, 0, &second) && said(0, "This is somebody else's ground") && S->refusal_count == 0, "%s / %s", told(S, 0), told(S, 1));
    CHECK(first != NONE32 && base_holder(S, S->pieces[first].base) == person_of(S, 1));
    /* Two hands on one wall: it comes down once */
    pair(1, 0, "Builders");
    const u32 wall = put(1, "wall_wood", v3_add(at, v3(3, 0, -1.5f)), 0);
    stand(0, v3_add(at, v3(2, 0.05f, 3)), piece_center(S, wall)); stand(1, v3_add(at, v3(4, 0.05f, 3)), piece_center(S, wall));
    order(&D, 0, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .a = wall, .slots = NO_SLOTS });
    CHECK(take_apart(1, wall) == REFUSE_GONE && !S->pieces[wall].used && S->people[person_of(S, 1)].pieces == 1);
    /* Two for one bed */
    const u32 bed = put(1, "bed_roll", v3_add(at, v3(3, 0, 0.5f)), 0);
    stand(1, v3_add(at, v3(4, 0.05f, 3)), piece_center(S, bed));
    lock(1, bed, LOCK_CREW);
    stand(0, v3_add(at, v3(2, 0.05f, 3)), piece_center(S, bed));
    order(&D, 0, (sim_cmd){ .kind = CMD_USE_PIECE, .a = bed, .slots = NO_SLOTS });
    order(&D, 1, (sim_cmd){ .kind = CMD_USE_PIECE, .a = bed, .slots = NO_SLOTS });
    tick(S, &D);
    CHECK(S->players[1].bed_piece == bed && S->players[0].bed_piece == NONE32, "the owner's word counts, whoever was first: %u %u", S->players[0].bed_piece, S->players[1].bed_piece);
    /* Leaving the crew and taking its wall down in the same tick */
    const u32 wall2 = put(1, "wall_wood", v3_add(at, v3(3, 0, -1.5f)), 0);
    run(10 * SECOND);
    stand(0, v3_add(at, v3(2, 0.05f, 3)), piece_center(S, wall2));
    order(&D, 0, (sim_cmd){ .kind = CMD_CREW, .a = CREW_LEAVE, .slots = NO_SLOTS });
    CHECK(take_apart(0, wall2) == REFUSE_LOCKED && S->pieces[wall2].used && !crew_of(0), "first the word, then the deed: too late");

    /* Two bring the same part to the climate station in one tick: one of them repairs it, the other keeps the part */
    u32 core = NONE32;
    for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used && C.pieces[S->pieces[i].def].device == DEVICE_CLIMATE_CORE) core = (u32)i;
    CHECK(core != NONE32, "the world has a climate station");
    if (core != NONE32) {
        snprintf(S->people[person_of(S, 2)].name, NAME_SIZE, "Second"); snprintf(S->people[person_of(S, 3)].name, NAME_SIZE, "Third");
        give(2, "climate_part_1", 1); give(3, "climate_part_1", 1); give(3, "climate_part_2", 1);
        at_piece(2, core, 2, 2); at_piece(3, core, -2, 2);
        order(&D, 3, (sim_cmd){ .kind = CMD_USE_PIECE, .a = core, .slots = NO_SLOTS });
        order(&D, 2, (sim_cmd){ .kind = CMD_USE_PIECE, .a = core, .slots = NO_SLOTS });
        tick(S, &D);
        CHECK(S->climate_stage == 1 && has(3, "climate_part_1") == 0 && has(2, "climate_part_1") == 1 && strstr(told(S, 2), "The core needs"), "stage %d: %s / %s", S->climate_stage, told(S, 2), told(S, 3));
        CHECK(S->climate_by[0].person == person_of(S, 3) + 1 && !strcmp(S->climate_by[0].name, "Third") && S->climate_by[0].tick == S->tick - 1 && !S->climate_by[1].person);
        use(3, core);
        CHECK(S->climate_stage == 2 && S->climate_by[1].person == person_of(S, 3) + 1);
        /* Nothing is built around it, by nobody */
        CHECK(claim_problem(S, 2, v3_add(S->pieces[core].pos, v3(12, 0, 0)), piece_of("wall_wood")) && strstr(claim_problem(S, 2, v3_add(S->pieces[core].pos, v3(12, 0, 0)), piece_of("wall_wood")), "climate station"));
    }
    sim_destroy(S);
    printf("  in one tick: one base on free ground, one wall down, one bed, one part in the climate station; whoever brought a part is remembered\n");
}

/* --- whose ground --- */

static u32 own_ground(u32 who, vec3 pos) { const char *why = claim_problem(S, who, pos, piece_of("foundation_wood")); return why ? 0 : 1; }
static const char *why_not(u32 who, vec3 pos) { const char *why = claim_problem(S, who, pos, piece_of("foundation_wood")); return why ? why : ""; }

static void test_claims(void) {
    const vec3 at = world(6, 35);
    const home h = house(0, at);
    const float cell = 16;
    /* The house is in one square of the 16 m grid. That square and the ones around it are the holder's ground; a base
     * worth the name (six pieces) keeps strangers one square further off */
    CHECK(S->bases[S->pieces[h.floor].base].pieces == 8);
    CHECK(strstr(why_not(1, v3_add(at, v3(5, 0, 5))), "somebody else's ground") && strstr(why_not(1, v3_add(at, v3(cell, 0, 0))), "somebody else's ground") && strstr(why_not(1, v3_add(at, v3(-cell, 0, cell))), "somebody else's ground"));
    CHECK(strstr(why_not(1, v3_add(at, v3(2 * cell, 0, 0))), "Too close") && strstr(why_not(1, v3_add(at, v3(-2 * cell, 0, 2 * cell))), "Too close") && strstr(why_not(1, v3_add(at, v3(0, 0, -2 * cell))), "Too close"));
    CHECK(own_ground(1, v3_add(at, v3(3 * cell, 0, 0))) && own_ground(1, v3_add(at, v3(0, 0, -3 * cell))) && own_ground(0, v3_add(at, v3(cell, 0, 0))) && own_ground(0, v3_add(at, v3(5, 0, 5))));
    /* As a player meets it: the ghost is red, and the order is not carried out */
    stand(1, v3_add(at, v3(cell, 0, 4)), v3_add(at, v3(cell, 0, 0)));
    placement ghost;
    build_snap(S, 1, piece_of("foundation_wood"), player_eye(S, 1), look_dir(S->players[1].yaw, S->players[1].pitch), 0, &ghost);
    CHECK(!ghost.ok && strstr(ghost.why, "somebody else's ground"), "the ghost: %s", ghost.why);
    CHECK(build_looking(S, &D, 1, "foundation_wood", v3_add(at, v3(cell, -0.1f, 0))) == NONE32 && said(1, "This is somebody else's ground") && S->refusal_count == 0, "%s", told(S, 1));
    stand(1, v3_add(at, v3(3 * cell, 0, 4)), v3_add(at, v3(3 * cell, 0, 0)));
    const u32 camp = build_looking(S, &D, 1, "foundation_wood", v3_add(at, v3(3 * cell, -0.1f, 0)));
    CHECK(camp != NONE32 && base_holder(S, S->pieces[camp].base) == person_of(S, 1), "three squares away is free ground: %s", told(S, 1));
    /* A campfire is no base worth the name: its square and those around it, no more */
    CHECK(S->bases[S->pieces[camp].base].pieces == 1 && own_ground(2, v3_add(at, v3(5 * cell, 0, 0))) && !own_ground(2, v3_add(at, v3(4 * cell, 0, 0))) && !own_ground(2, v3_add(at, v3(3 * cell, 0, 5))));

    /* A crew mate builds in the holder's base and near it. But two people's bases do not grow into one */
    pair(0, 3, "Homestead");
    CHECK(own_ground(3, v3_add(at, v3(5, 0, 5))) && own_ground(3, v3_add(at, v3(cell, 0, 0))) && own_ground(3, v3_add(at, v3(-2 * cell, 0, 0))));
    const u32 theirs = put(3, "foundation_wood", v3_add(at, v3(-3 * cell, 0, 0)), 0), reach = put(3, "foundation_wood", v3_add(at, v3(-cell, 0, 0)), 0);
    CHECK(theirs != NONE32 && reach != NONE32 && base_holder(S, S->pieces[theirs].base) == person_of(S, 3) && S->pieces[reach].base == S->pieces[h.floor].base && S->pieces[theirs].base != S->pieces[h.floor].base);
    CHECK(strstr(why_not(3, v3_add(at, v3(-2 * cell, 0, 0))), "grow into one") && strstr(why_not(0, v3_add(at, v3(-2 * cell, 0, 0))), "grow into one"), "%s", why_not(3, v3_add(at, v3(-2 * cell, 0, 0))));

    /* Where people arrive, and at the climate station, nothing is built by anybody */
    const vec3 start = S->layout->pois[0].pos, station = S->layout->pois[1].pos;
    CHECK(strstr(why_not(4, v3_add(start, v3(20, 0, 20))), "where people arrive") && strstr(why_not(4, v3_add(start, v3(-39, 0, 0))), "where people arrive") && !strstr(why_not(4, v3_add(start, v3(45, 0, 0))), "arrive"));
    CHECK(strstr(why_not(4, station), "climate station"));
    for (int w = 0; w < 300; w++) CHECK(v3_dist(player_shore(S, NOBODY), start) < 35, "everybody arrives inside the ground that is kept free");

    /* So much and no more for one person: pieces, machines, bases. And the last quarter of the world's room is for those who have little */
    person *const q = &S->people[person_of(S, 4)];
    const vec3 free_ground = v3_add(at, v3(0, 0, 6 * cell));
    CHECK(own_ground(4, free_ground));
    q->pieces = 2999;
    CHECK(own_ground(4, free_ground));
    q->pieces = 3000;
    CHECK(strstr(why_not(4, free_ground), "as much as one may"));
    q->pieces = 0; q->devices = 400;
    CHECK(own_ground(4, free_ground) && claim_problem(S, 4, free_ground, piece_of("chest_wood")) && strstr(claim_problem(S, 4, free_ground, piece_of("chest_wood")), "machines"));
    q->devices = 0;
    const int top = S->piece_top;
    S->piece_top = MAX_PIECES / 4 * 3;
    q->pieces = 374;
    CHECK(own_ground(4, free_ground));
    q->pieces = 375;
    CHECK(strstr(why_not(4, free_ground), "as much as one may"), "the world is nearly full");
    S->piece_top = top;
    q->pieces = 0;
    for (int k = 0; k < 8; k++) CHECK(put(4, "campfire", v3_add(at, v3((float)(k - 4) * 4 * cell, 0, 8 * cell)), 0) != NONE32);
    people_recount(S);
    CHECK(q->pieces == 8 && strstr(why_not(4, v3_add(at, v3(0, 0, 12 * cell))), "too many bases") && own_ground(4, v3_add(at, v3(3, 0, 8 * cell + 3))), "eight bases are enough: %s", why_not(4, v3_add(at, v3(0, 0, 12 * cell))));
    /* The host puts things where it likes. In somebody's base they are that one's from the start, and their crew's */
    const u32 own = S->people[person_of(S, 0)].pieces, fire = put(5, "campfire", v3_add(at, v3(5, 0, 5)), 0);
    CHECK(put(4, "campfire", v3_add(at, v3(0, 0, 12 * cell)), 0) != NONE32 && fire != NONE32);
    CHECK(S->pieces[fire].owner == person_of(S, 0) && S->pieces[fire].base == S->pieces[h.floor].base && S->people[person_of(S, 0)].pieces == own + 1 && !S->people[person_of(S, 5)].pieces);
    CHECK(sim_may(S, 0, fire, RIGHT_LOCK) && sim_may(S, 3, fire, RIGHT_CHANGE) && !sim_may(S, 5, fire, RIGHT_CHANGE));

    /* A stranger in the doorway does not keep the door open; a friend is not squeezed */
    CHECK(door(0, &h) == REFUSE_NONE && S->pieces[h.door].open);
    const vec3 sill = v3_add(S->pieces[h.door].pos, v3(0, 0.05f, 0));
    stand(3, sill, v3_add(sill, v3(0, 1, 5)));
    door(0, &h);
    CHECK(S->pieces[h.door].open && said(0, "The door is blocked"), "a crew mate stands in it: %s", told(S, 0));
    stand(3, v3_add(at, v3(0, 0.05f, 0.9f)), sill);
    stand(2, sill, v3_add(sill, v3(0, 1, 5)));
    CHECK(door(0, &h) == REFUSE_NONE && !S->pieces[h.door].open && fabsf(S->players[2].body.pos.z - sill.z) > 0.6f, "a stranger is put outside: %.2f m from the sill, %s", (double)(S->players[2].body.pos.z - sill.z), told(S, 0));
    run(SECOND);
    CHECK(isfinite(S->players[2].body.pos.y) && fabsf(S->players[2].body.pos.z - sill.z) > 0.4f && !S->players[2].life.dead);
    sim_destroy(S);
    printf("  ground: a base keeps strangers one square of 16 m away, a real one two; no building at the start or the climate station; 3000 pieces, 400 machines, 8 bases each\n");
}

/* --- what one built is one's own, wherever it stands --- */

static u32 last_link(void) { u32 n = 0; for (int i = 0; i < S->link_top; i++) n += S->links[i].used; return n; }
static u32 console_put(u32 who, const char *id, vec3 pos) {      /* put(), where a no is an answer */
    order(&D, who, (sim_cmd){ .kind = CMD_BUILD, .trusted = 1, .a = (u32)piece_of(id), .pos = pos, .slots = NO_SLOTS });
    tick(S, &D);
    u32 index = NONE32;
    saw(S, EV_PIECE_PLACED, who, &index);
    return index;
}
/* Pieces whose owner is neither the holder of their base nor of the holder's crew: there must be none */
static int strays(void) {
    int n = 0;
    for (u32 i = 0; i < (u32)S->piece_top; i++) {
        const piece *const p = &S->pieces[i];
        const int stray = p->used && p->owner != NOBODY && !friends(S, p->owner, base_holder(S, p->base));
        CHECK(!p->used || stray == (piece_whose(S, i) != p->owner), "piece %u: owner %u, by the rule %u", i, p->owner, piece_whose(S, i));
        n += stray;
    }
    return n;
}

static void test_builder(void) {
    const vec3 at = world(4, 41);
    const float cell = 16;
    snprintf(S->people[person_of(S, 0)].name, NAME_SIZE, "Bob");
    snprintf(S->people[person_of(S, 1)].name, NAME_SIZE, "Ann");
    house(0, at);
    /* Inside Bob's ground Ann builds nothing by hand, and the answer is whose it is */
    const vec3 in = v3_add(at, v3(cell, 0, 0)), near = v3_add(at, v3(2 * cell, 0, 0)), out = v3_add(at, v3(3 * cell, 0, 0));
    stand(1, v3_add(in, v3(0, 0, 3)), in);
    CHECK(try(1, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("purifier"), .pos = in }) == REFUSE_NONE && !saw(S, EV_PIECE_PLACED, 1, 0) && said(1, "This is Bob's ground"), "%s", told(S, 1));
    /* From the console she does, for him: his to wire, upgrade and take apart, not hers */
    const u32 gift[] = { console_put(1, "purifier", in), console_put(1, "generator", v3_add(in, v3(2.5f, 0, 0))), console_put(1, "foundation_wood", v3_add(in, v3(-3.5f, 0.1f, 0.5f))) };
    CHECK(gift[0] != NONE32 && gift[1] != NONE32 && gift[2] != NONE32 && !S->people[person_of(S, 1)].pieces && !strays(), "from the console: %s", told(S, 1));
    if (gift[0] == NONE32 || gift[1] == NONE32 || gift[2] == NONE32) { sim_destroy(S); return; }
    for (int k = 0; k < 3; k++) CHECK(S->pieces[gift[k]].owner == person_of(S, 0) && sim_may(S, 0, gift[k], RIGHT_CHANGE) && !sim_may(S, 1, gift[k], RIGHT_CHANGE), "gift %d", k);
    at_piece(1, gift[0], 0.5f, 2.6f);
    CHECK(take_apart(1, gift[0]) != REFUSE_NONE && S->pieces[gift[0]].used && said(1, "This is not yours"), "%s", told(S, 1));
    stand(1, v3_add(near, v3(0, 0, 9)), near);
    at_piece(0, gift[0], 0.5f, 2.6f);
    CHECK(try(0, (sim_cmd){ .kind = CMD_LINK, .a = S->pieces[gift[1]].device, .b = S->pieces[gift[0]].device, .n = LINK_POWER }) == REFUSE_NONE && last_link() == 1, "he wires them: %s", told(S, 0));
    at_piece(0, gift[2], 0.5f, 3);
    CHECK(try(0, (sim_cmd){ .kind = CMD_UPGRADE_PIECE, .a = gift[2] }) == REFUSE_NONE && S->pieces[gift[2]].def == C.pieces[piece_of("foundation_wood")].upgrade_to, "he upgrades one: %s", told(S, 0));
    for (int k = 0; k < 3; k++) { at_piece(0, gift[k], 0.5f, 2.6f); CHECK(take_apart(0, gift[k]) == REFUSE_NONE && !S->pieces[gift[k]].used, "he takes gift %d apart: %s", k, told(S, 0)); }
    stand(1, v3_add(near, v3(0, 0, 3)), near);
    CHECK(try(1, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("purifier"), .pos = near }) == REFUSE_NONE && !saw(S, EV_PIECE_PLACED, 1, 0) && said(1, "Too close to Bob's base"), "%s", told(S, 1));
    char text[64];
    const char *const full = "You have built as much as one may";
    CHECK(claim_named(S, 1, near, full, text, sizeof text) == full && !claim_named(S, 1, near, 0, text, sizeof text), "another reason stays as it is");

    /* Just outside, by hand: hers to wire, to unwire, to upgrade, to mend and to take apart */
    stand(1, v3_add(out, v3(0, 0, 3)), out);
    const u32 pure = build_looking(S, &D, 1, "purifier", out), gen = build_looking(S, &D, 1, "generator", v3_add(out, v3(2.5f, 0, 0))), floor_ = build_looking(S, &D, 1, "foundation_wood", v3_add(out, v3(-3.5f, 0, 0.5f)));
    CHECK(pure != NONE32 && gen != NONE32 && floor_ != NONE32 && !strays());
    /* ... and closer than a hand may, from the console: no part of his base, so it is hers as well */
    stand(1, v3_add(near, v3(0, 0, 3)), near);
    const u32 close_ = console_put(1, "purifier", near);
    CHECK(close_ != NONE32 && piece_whose(S, close_) == person_of(S, 1) && sim_may(S, 1, close_, RIGHT_CHANGE) && !sim_may(S, 0, close_, RIGHT_CHANGE), "%s", told(S, 1));
    if (pure == NONE32 || gen == NONE32 || floor_ == NONE32 || close_ == NONE32) { sim_destroy(S); return; }
    /* Bob's base does not grow over hers, and not even the console makes one of the two */
    stand(0, v3_add(in, v3(0, 0, 3)), in);
    CHECK(try(0, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of("foundation_wood"), .pos = in }) == REFUSE_NONE && !saw(S, EV_PIECE_PLACED, 0, 0) && said(0, "This is Ann's ground"), "%s", told(S, 0));
    for (u32 w = 0; w < 3; w++) { stand(w, v3_add(in, v3((float)w - 1, 0, 3)), in); CHECK(console_put(w, "foundation_wood", in) == NONE32 && said(w, "Two people's bases would grow into one"), "%s", told(S, w)); }
    run(6 * SECOND);
    stand(1, v3_add(out, v3(0, 0, 3)), piece_center(S, pure));
    const u16 dp = S->pieces[pure].device, dg = S->pieces[gen].device;
    CHECK(try(1, (sim_cmd){ .kind = CMD_LINK, .a = dg, .b = dp, .n = LINK_POWER }) == REFUSE_NONE && last_link() == 1, "wired: %s", told(S, 1));
    CHECK(try(1, (sim_cmd){ .kind = CMD_UNLINK, .a = dp }) == REFUSE_NONE && !last_link(), "unwired: %s", told(S, 1));
    S->pieces[pure].hp *= 0.5f;
    CHECK(try(1, (sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = pure }) == REFUSE_NONE && S->pieces[pure].hp == C.pieces[S->pieces[pure].def].hp, "mended: %s", told(S, 1));
    at_piece(1, floor_, 0.5f, 3);
    CHECK(try(1, (sim_cmd){ .kind = CMD_UPGRADE_PIECE, .a = floor_ }) == REFUSE_NONE && S->pieces[floor_].def == C.pieces[piece_of("foundation_wood")].upgrade_to, "upgraded: %s", told(S, 1));
    const u32 mine[] = { pure, gen, floor_, close_ };
    for (size_t k = 0; k < COUNT(mine); k++) {
        at_piece(1, mine[k], 0.5f, 2.6f);
        CHECK(take_apart(1, mine[k]) == REFUSE_NONE && !S->pieces[mine[k]].used, "piece %zu of hers: %s", k, told(S, 1));
    }

    /* As his crew mate she builds there, and it is hers. Once they part it is his by the rule of leaving, and is called so */
    pair(0, 1, "Neighbours");
    const u32 guest = put(1, "purifier", in, 0);
    CHECK(guest != NONE32 && piece_whose(S, guest) == person_of(S, 1) && !strays());
    run(11 * SECOND);
    crewdo(1, CREW_LEAVE, 0, 0);
    CHECK(guest != NONE32 && S->pieces[guest].owner == person_of(S, 0) && piece_whose(S, guest) == person_of(S, 0) && !sim_may(S, 1, guest, RIGHT_CHANGE) && !strays());
    /* A save made while what the console put on others' ground was called its builder's: the piece is the holder's from the first tick on */
    if (guest != NONE32) S->pieces[guest].owner = (u16)person_of(S, 1);
    CHECK(strays() == 1 && piece_whose(S, guest) == person_of(S, 0));
    char error[128] = "";
    CHECK(sim_save(S, SAVE) == 0 && sim_load(S, SAVE, error, sizeof error) == 0, "%s", error);
    run(1);
    CHECK(!strays() && S->pieces[guest].owner == person_of(S, 0));
    sim_destroy(S);

    /* Four who build at random on a few squares, by hand and from the console, take apart, found crews and leave them:
     * whatever is placed is its builder's to take apart, or from the console on a stranger's ground the holder's, and at the
     * end of every step every owner is the holder of the base or of their crew */
    const vec3 mid = world(4, 42);
    rng r = rng_seed(5);
    int placed = 0, no = 0, parted = 0, gone = 0, gifts = 0;
    static const char *const kinds[] = { "purifier", "generator", "campfire", "chest_wood" };
    for (int t = 0; t < 6000; t++) {
        const u32 w = rng_below(&r, 4);
        if (rng_below(&r, 12) == 0) {
            for (u32 k = 0; k < 4; k++) S->people[person_of(S, k)].rights = (u32)S->tick - MINUTE;     /* crews may change again at once */
            const u32 other = (w + 1 + rng_below(&r, 3)) % 4;
            if (crew_of(w)) { crewdo(w, CREW_LEAVE, 0, 0); parted++; }
            else if (crew_of(other)) { if (crew_of(other)->founder == person_of(S, other)) { crewdo(other, CREW_INVITE, w, 0); crewdo(w, CREW_ACCEPT, 0, 0); } }
            else { char name[8]; snprintf(name, sizeof name, "Crew%u", w); crewdo(w, CREW_CREATE, 0, name); }
        } else if (rng_below(&r, 2)) {
            const vec3 to = v3_add(mid, v3(floorf(rng_range(&r, -12, 12)) * 8, 0, floorf(rng_range(&r, -12, 12)) * 8));
            put_player(S, w, to.x, to.z + 3);
            const u8 console = rng_below(&r, 2) == 0;
            order(&D, w, (sim_cmd){ .kind = CMD_BUILD, .trusted = console, .a = (u32)piece_of(kinds[rng_below(&r, COUNT(kinds))]), .pos = v3(to.x, S->players[w].body.pos.y, to.z), .slots = NO_SLOTS });
            tick(S, &D);
            u32 i = NONE32;
            if (!saw(S, EV_PIECE_PLACED, w, &i)) { no++; continue; }
            placed++;
            const u32 me = person_of(S, w), holder = base_holder(S, S->pieces[i].base);
            const int theirs = console && !friends(S, me, holder);
            gifts += theirs;
            CHECK(S->pieces[i].owner == (theirs ? holder : me) && sim_may(S, w, i, RIGHT_CHANGE) == !theirs, "step %d: player %u built it, it is %u's, the base %u's", t, w, S->pieces[i].owner, holder);
            if (!theirs && rng_below(&r, 2) == 0) { at_piece(w, i, 0.3f, 2.4f); gone += take_apart(w, i) == REFUSE_NONE && !S->pieces[i].used; }
        } else if (S->piece_top) {
            const u32 i = rng_below(&r, (u32)S->piece_top);
            const u32 by = S->pieces[i].used ? person_slot(S, S->pieces[i].owner) : NOBODY;
            if (by != NOBODY) { order(&D, by, (sim_cmd){ .kind = CMD_REMOVE_PIECE, .trusted = 1, .a = i, .slots = NO_SLOTS }); tick(S, &D); }
        }
        const int n = strays();
        CHECK(!n, "step %d: %d pieces of strangers in a base", t, n);
        if (n) break;
    }
    CHECK(placed > 200 && no > 200 && parted > 50 && gone > 40 && gifts > 40, "%d placed, %d of them gifts, %d refused, %d parted, %d taken apart at once", placed, gifts, no, parted, gone);
    sim_destroy(S);
    printf("  builders: what may be built is its builder's to wire, upgrade and take apart; what the console puts in somebody's base is theirs (%d placed, %d of them so, %d refused, crews parted %d times)\n", placed, gifts, no, parted);
}

/* --- stations --- */

static refusal_reason craft_at(u32 who, u32 dev, int count) { return try(who, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)content_find_recipe(&C, "charcoal_tablet"), .b = dev, .n = (u32)count, .slots = NO_SLOTS }); }
static void stock(u32 who, int units) { give(who, "charcoal", units); give(who, "clay", units); }

static void test_stations(void) {
    const vec3 at = world(4, 36);
    const home h = house(0, at);
    const u32 dev = S->pieces[h.bench].device, crate = S->devices[dev].container, a = person_of(S, 0), b = person_of(S, 1);
    const vec3 by_b = v3_add(at, v3(2.2f, 0.05f, 0.2f)), by_c = v3_add(at, v3(2.4f, 0.05f, -0.6f)), by_a = v3_add(at, v3(1.6f, 0.05f, -0.2f));
    stand(0, by_a, piece_center(S, h.bench));
    CHECK(lock(0, h.bench, LOCK_ALL) == REFUSE_NONE);
    for (u32 w = 1; w < 3; w++) { stock(w, 4); stand(w, w == 1 ? by_b : by_c, piece_center(S, h.bench)); }
    /* While nobody's work is in it, it is open to all who may use it */
    CHECK(use(1, h.bench) == REFUSE_NONE && use(2, h.bench) == REFUSE_NONE && S->players[1].open_device == dev && S->players[2].open_device == dev && station_user(S, dev) == NOBODY);
    /* Two set it going in one tick: it is the first one's, the other keeps their things and the panel shuts */
    order(&D, 1, (sim_cmd){ .kind = CMD_CRAFT, .a = (u32)content_find_recipe(&C, "charcoal_tablet"), .b = dev, .n = 2, .slots = NO_SLOTS });
    CHECK(craft_at(2, dev, 1) == REFUSE_LOCKED && station_user(S, dev) == b && S->devices[dev].queue[0].count == 2 && !S->devices[dev].queue[1].count, "%s / %s", told(S, 1), told(S, 2));
    CHECK(has(2, "charcoal") == 4 && has(1, "charcoal") == 2 && S->players[2].open_device == NONE32 && S->players[1].open_device == dev);
    /* Nobody else opens it, adds to it, stops it or reaches into it */
    CHECK(use(2, h.bench) == REFUSE_LOCKED && craft_at(2, dev, 1) == REFUSE_LOCKED && try(2, (sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = dev }) == REFUSE_LOCKED && S->devices[dev].queue[0].count == 2);
    CHECK(try(2, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_NOT_OPEN && try(2, (sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .a = dev }) == REFUSE_LOCKED);
    /* But for its owner, who is never shut out of what is theirs; the work is not theirs to stop all the same */
    CHECK(use(0, h.bench) == REFUSE_NONE && S->players[0].open_device == dev);
    try(0, (sim_cmd){ .kind = CMD_CRAFT_CANCEL, .a = 0, .b = dev });
    CHECK(S->devices[dev].queue[0].count == 2 && said(0, "Somebody else's work"));
    try(0, (sim_cmd){ .kind = CMD_CLOSE });
    /* The owner locks it meanwhile: the worker still fetches what is theirs, and sets nothing more going */
    CHECK(lock(0, h.bench, LOCK_CREW) == REFUSE_NONE);
    run(2);
    CHECK(S->players[1].open_device == dev, "the panel of the one whose work it is stays open");
    CHECK(craft_at(1, dev, 1) == REFUSE_LOCKED && S->devices[dev].queue[0].count && !S->devices[dev].queue[1].count);
    run(20 * SECOND);
    CHECK(!S->devices[dev].queue[0].count && slots_count(S->containers[crate].slot, CONTAINER_SLOTS, item_of("charcoal_tablet")) == 4 && station_user(S, dev) == b, "done: %d tablets", slots_count(S->containers[crate].slot, CONTAINER_SLOTS, item_of("charcoal_tablet")));
    CHECK(use(2, h.bench) == REFUSE_LOCKED, "and nobody else's meanwhile");
    CHECK(try(1, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_NONE && has(1, "charcoal_tablet") == 4);
    /* They close it with nothing left to do: it is free. To them it is locked now like to any stranger */
    try(1, (sim_cmd){ .kind = CMD_CLOSE });
    CHECK(station_user(S, dev) == NOBODY && use(1, h.bench) == REFUSE_LOCKED);
    stand(0, by_a, piece_center(S, h.bench));
    CHECK(lock(0, h.bench, LOCK_ALL) == REFUSE_NONE && use(2, h.bench) == REFUSE_NONE && S->players[2].open_device == dev);
    try(2, (sim_cmd){ .kind = CMD_CLOSE });

    /* Somebody sets it going and walks off: what it makes waits five minutes for them, then it is whoever comes */
    CHECK(use(1, h.bench) == REFUSE_NONE && craft_at(1, dev, 1) == REFUSE_NONE && station_user(S, dev) == b);
    stand(1, v3_add(at, v3(0, 0.05f, 30)), at);
    run(12 * SECOND);
    CHECK(S->players[1].open_device == NONE32 && !S->devices[dev].queue[0].count && station_user(S, dev) == b && use(2, h.bench) == REFUSE_LOCKED);
    S->tick += 5 * MINUTE;
    CHECK(station_user(S, dev) == NOBODY && use(2, h.bench) == REFUSE_NONE && try(2, (sim_cmd){ .kind = CMD_QUICK_MOVE, .a = 200 }) == REFUSE_NONE && has(2, "charcoal_tablet") == 2);
    /* Work of somebody whose record is gone is nobody's */
    try(2, (sim_cmd){ .kind = CMD_CLOSE });
    S->devices[dev].queue[0] = (typeof(S->devices[dev].queue[0])){ .recipe = (u16)content_find_recipe(&C, "charcoal_tablet"), .count = 1, .who = NOBODY, .inputs = { EMPTY_STACK, EMPTY_STACK, EMPTY_STACK, EMPTY_STACK, EMPTY_STACK, EMPTY_STACK } };
    CHECK(station_user(S, dev) == NOBODY && use(2, h.bench) == REFUSE_NONE);
    (void)a;
    sim_destroy(S);
    printf("  stations: one person's work at a time, theirs to fetch for five minutes, the owner is never shut out\n");
}

/* --- harm --- */

static void heal(void) { for (int w = 0; w < S->player_top; w++) { S->players[w].life.dead = 0; S->players[w].life.health = 100; S->players[w].life.bleeding = 0; S->players[w].fight_until = 0; } }
static float health(u32 who) { return S->players[who].life.dead ? 0 : S->players[who].life.health; }

/* --- material from the chests --- */

static int draws_on(u32 who, u32 index) {
    u16 near[STOCK_CHESTS];
    const int n = stock_chests(S, who, S->players[who].body.pos, near);
    for (int i = 0; i < n; i++) if (near[i] == S->devices[S->pieces[index].device].container) return 1;
    return 0;
}
static container *box_of(u32 index) { return &S->containers[S->devices[S->pieces[index].device].container]; }
static int in_box(u32 index, const char *id) { return slots_count(box_of(index)->slot, box_of(index)->slots, item_of(id)); }

static void test_stock(void) {
    const vec3 at = world(4, 37);
    pair(0, 1, "Chests");                                                   /* 2 and 3 are strangers, also to each other */
    const home h = house(0, at);
    const u32 mates = put(1, "crate_metal", v3_add(at, v3(-0.9f, 0, -0.6f)), 0);
    CHECK(mates != NONE32);
    if (mates == NONE32) { sim_destroy(S); return; }
    const vec3 spot = v3_add(at, v3(1.5f, 0.05f, -0.4f));
    for (u32 w = 0; w < 4; w++) stand(w, v3_add(spot, v3(0.6f * (float)w - 1, 0, 0)), at);
    for (u32 w = 0; w < 4; w++) S->players[w].cheats.build_free = 0;
    for (u32 w = 0; w < 4; w++) for (int i = 0; i < BAG_SLOTS; i++) S->players[w].bag[i] = EMPTY_STACK;
    CHECK(draws_on(0, h.chest) && draws_on(0, mates) && draws_on(1, h.chest) && draws_on(1, mates) && !draws_on(2, h.chest) && !draws_on(3, mates), "the crew's, and nobody else's");
    /* Open to all is not theirs: a stranger may open it and take, by hand */
    CHECK(lock(0, h.chest, LOCK_ALL) == REFUSE_NONE && sim_may(S, 2, h.chest, RIGHT_USE) && !draws_on(2, h.chest) && draws_on(1, h.chest));
    /* Private: its owner alone. Not even the holder of the base, who may open it */
    CHECK(lock(0, h.chest, LOCK_PRIVATE) == REFUSE_NONE && draws_on(0, h.chest) && !draws_on(1, h.chest));
    CHECK(lock(1, mates, LOCK_PRIVATE) == REFUSE_NONE && sim_may_open(S, 0, S->pieces[mates].device) && !draws_on(0, mates) && draws_on(1, mates));

    /* And so it goes with orders. Planks take logs by hand */
    const int plank = content_find_recipe(&C, "plank");
    const sim_cmd saw_up = { .kind = CMD_CRAFT, .a = (u32)plank, .b = NONE32, .n = 1, .slots = NO_SLOTS };
    box_of(h.chest)->slot[0] = stack_make(&C, item_of("log"), 10, 50);
    box_of(mates)->slot[0] = stack_make(&C, item_of("plank"), 20, 50);
    try(1, saw_up); CHECK(!S->players[1].craft[0].count, "from a private chest of the holder");
    try(2, saw_up); CHECK(!S->players[2].craft[0].count, "from a stranger's");
    try(0, saw_up); CHECK(S->players[0].craft[0].count == 1 && in_box(h.chest, "log") < 10, "%s", told(S, 0));
    /* A wish for what one can't draw on is no way in */
    CHECK(lock(0, h.chest, LOCK_CREW) == REFUSE_NONE);
    sim_cmd asks = saw_up;
    asks.slots[0] = stock_wish(&box_of(h.chest)->slot[0]);
    const int logs = in_box(h.chest, "log");
    CHECK(try(2, asks) == REFUSE_NONE && !S->players[2].craft[0].count && in_box(h.chest, "log") == logs);

    /* Two want the last of it in one tick: it goes to one of them, and there is no more of it than there was */
    const int need = C.recipes[plank].inputs[0].count;
    box_of(h.chest)->slot[0].count = (u16)need;
    order(&D, 1, saw_up);
    S->players[0].craft[0].count = 0;
    try(0, saw_up);
    CHECK((S->players[0].craft[0].count != 0) + (S->players[1].craft[0].count != 0) == 1 && !in_box(h.chest, "log"), "%d and %d", S->players[0].craft[0].count, S->players[1].craft[0].count);

    /* Walls: a stranger's own ground is out of the question here, but mending is for everybody, from their own */
    S->pieces[h.wall].hp *= 0.3f;
    stand(2, spot, piece_center(S, h.wall));
    const float hurt = S->pieces[h.wall].hp;
    CHECK(lock(1, mates, LOCK_CREW) == REFUSE_NONE);
    CHECK(try(2, (sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = h.wall }) == REFUSE_NONE && S->pieces[h.wall].hp <= hurt && in_box(mates, "plank") == 20 && strstr(told(S, 2), "Needs "), "%s", told(S, 2));
    stand(0, spot, piece_center(S, h.wall));
    CHECK(try(0, (sim_cmd){ .kind = CMD_REPAIR_PIECE, .a = h.wall }) == REFUSE_NONE, "%s", told(S, 0));
    printf("  chests: %s\n", S->pieces[h.wall].hp > hurt ? "a wall was mended from a crew mate's" : told(S, 0));
    CHECK(S->pieces[h.wall].hp > hurt || !in_box(mates, "plank") || strstr(told(S, 0), "Needs "));

    /* Parted: at once nothing of the other's any more. The base is its holder's */
    CHECK(draws_on(1, h.chest));
    run(10 * SECOND);
    crewdo(1, CREW_LEAVE, 0, 0);
    CHECK(!draws_on(1, h.chest) && draws_on(0, h.chest));
    /* The dead make nothing, and what lies in the world's crates is nobody's stock */
    stand(3, v3_add(at, v3(60, 0, 60)), at);
    u16 near[STOCK_CHESTS];
    CHECK(!stock_chests(S, 3, S->players[3].body.pos, near) && !stock_chests(S, 0, S->players[3].body.pos, near));
    for (int i = 0; i < S->layout->loot_count; i += 40) CHECK(!stock_chests(S, 0, S->layout->loot[i].pos, near) || v3_dist(S->layout->loot[i].pos, at) < 60);
    sim_destroy(S);
    printf("  material from chests: one's own and the crew's in their base, never a stranger's, a private one or the world's; the last of it goes to one\n");
}

static void test_harm(void) {
    const vec3 at = world(4, 37);
    const home h = house(0, at);
    pair(0, 2, "Garrison");
    const u32 a = person_of(S, 0), b = person_of(S, 1), c = person_of(S, 2);
    /* A laser turret that needs no cable here: whom it shoots is the question */
    const int laser = piece_of("turret_laser");
    const float power = C.pieces[laser].power;
    C.pieces[laser].power = 0;
    const vec3 tower = v3_add(at, v3(0, 0, 14));
    const u32 pad = put(0, "foundation_wood", tower, 0), turret = put(0, "turret_laser", tower, 0);
    CHECK(pad != NONE32 && turret != NONE32);
    const u32 tdev = S->pieces[turret].device;
    for (u32 w = 0; w < 4; w++) stand(w, v3_add(tower, v3(7 * cosf((float)w * 1.57f), 0.05f, 7 * sinf((float)w * 1.57f))), S->pieces[turret].pos);
    heal();
    run(3 * SECOND);
    CHECK(S->devices[tdev].target == NONE32 && health(1) > 99 && health(3) > 99 && !S->players[1].fight_until, "peace: a turret looks at no player");
    S->rules.pvp = 1;
    for (int i = 0; i < 4 * SECOND && health(1) > 60 && health(3) > 60; i++) tick(S, &D);
    CHECK(S->devices[tdev].target >= TURRET_AT_PLAYER && (health(1) < 100 || health(3) < 100) && health(0) > 99 && health(2) > 99, "war: it shoots strangers and spares its crew: %.0f %.0f %.0f %.0f, target %x", (double)health(0), (double)health(1), (double)health(2), (double)health(3), S->devices[tdev].target);
    { const player *const shot = &S->players[health(1) < 100 ? 1 : 3]; CHECK(shot->harm == HARM_TURRET && shot->harm_what == a + 1, "and the blow is known as a turret's, and whose: %d of %d", shot->harm, shot->harm_what); }
    CHECK((S->players[1].fight_until > S->tick || S->players[3].fight_until > S->tick) && !S->players[0].fight_until && !S->players[2].fight_until, "who is shot at is in a fight");
    S->rules.pvp = 0;
    run(SECOND);
    CHECK(S->devices[tdev].target == NONE32, "and peace again");
    heal();

    /* Spikes */
    const u32 spikes = put(0, "spike_trap", v3_add(at, v3(14, -0.1f, 14)), 0);
    CHECK(spikes != NONE32);
    const vec3 on = v3_add(S->pieces[spikes].pos, v3(0, 0.05f, 0));
    stand(1, on, at);
    run(2 * SECOND);
    CHECK(health(1) > 99, "peace: spikes are for creatures");
    S->rules.pvp = 1;
    run(2 * SECOND);
    CHECK(health(1) < 99 && S->players[1].fight_until > S->tick, "war: they are for strangers too: %.0f", (double)health(1));
    CHECK(S->players[1].harm == HARM_TRAP && S->players[1].harm_what == a + 1, "a trap, and whose: %d of %d", S->players[1].harm, S->players[1].harm_what);
    stand(1, v3_add(on, v3(0, 0, 20)), at); stand(2, on, at);
    run(2 * SECOND);
    stand(2, v3_add(on, v3(3, 0, 20)), at); stand(0, on, at);
    run(2 * SECOND);
    CHECK(health(2) > 99 && health(0) > 99, "never for the crew of whoever set them");
    stand(0, v3_add(on, v3(-3, 0, 20)), at);
    heal();

    /* A mine waits for strangers, and only in war */
    const vec3 minefield = v3_add(at, v3(-14, -0.1f, 14));
    projectile *mine = projectile_launch(S, &(projectile){ .from_player = 1, .owner = (u16)a, .damage_type = DMG_EXPLOSIVE, .kind = PROJ_MINE, .pos = minefield, .damage = 130, .blast = 4, .life = 7000, .item = NONE16, .thrown = EMPTY_STACK });
    CHECK(mine && mine->used);
    S->rules.pvp = 0;
    stand(1, v3_add(minefield, v3(0.4f, 0.1f, 0)), at);
    run(SECOND);
    CHECK(mine->used && health(1) > 99, "peace: it stays where it lies");
    S->rules.pvp = 1;
    stand(1, v3_add(minefield, v3(0, 0, 30)), at); stand(2, v3_add(minefield, v3(0.4f, 0.1f, 0)), at);
    run(SECOND);
    CHECK(mine->used && health(2) > 99, "war: not under a crew mate");
    stand(2, v3_add(minefield, v3(3, 0, 30)), at); stand(1, v3_add(minefield, v3(0.4f, 0.1f, 0)), at);
    run(SECOND);
    CHECK(!mine->used && health(1) < 50, "but under a stranger: %.0f", (double)health(1));
    CHECK(S->players[1].harm == HARM_BLAST && S->players[1].harm_what == a + 1, "an explosive, and whose: %d of %d", S->players[1].harm, S->players[1].harm_what);
    heal();

    /* Explosives and fire at a wall: raze decides about the wall, pvp about the people behind it */
    const vec3 blast = v3_add(piece_center(S, h.wall), v3(0, 0, -1.2f));
    const float whole = S->pieces[h.wall].hp;
    stand(0, v3_add(blast, v3(1.5f, -1, -1.5f)), blast); stand(1, v3_add(blast, v3(-1.5f, -1, -1.5f)), blast); stand(2, v3_add(blast, v3(0, -1, -2.5f)), blast);
    S->rules.pvp = S->rules.raze = 0;
    const float heat = S->bases[S->pieces[h.wall].base].heat;
    explosion(S, blast, 5, 60, 1);
    CHECK(S->pieces[h.wall].hp == whole && health(0) > 99 && health(1) < 99 && !S->players[1].fight_until && !S->players[0].fight_until, "peace: one's own blast hurts oneself and nothing else: wall %.0f, %.0f %.0f", (double)S->pieces[h.wall].hp, (double)health(0), (double)health(1));
    CHECK(S->players[1].harm == HARM_BLAST && S->players[1].harm_what == b + 1, "one's own: %d of %d", S->players[1].harm, S->players[1].harm_what);
    CHECK(S->bases[S->pieces[h.wall].base].heat == heat, "nor does a stranger's noise bring raiders to the house: heat %.3f, was %.3f", (double)S->bases[S->pieces[h.wall].base].heat, (double)heat);
    heal();
    S->rules.raze = 1;
    explosion(S, blast, 5, 60, 1);
    CHECK(S->pieces[h.wall].hp < whole && health(0) > 99 && S->players[1].fight_until > S->tick, "raze: the wall is hurt, and whoever razes is in a fight");
    heal();
    S->pieces[h.wall].hp = whole;
    S->rules.raze = 0; S->rules.pvp = 1;
    explosion(S, blast, 5, 60, 1);
    CHECK(S->pieces[h.wall].hp == whole && health(0) < 99 && health(2) < 99 && S->players[0].fight_until > S->tick && S->players[1].fight_until > S->tick, "pvp without raze: people, not walls");
    heal();
    explosion(S, blast, 5, 60, 2);
    CHECK(health(0) > 99 && health(1) < 99 && health(2) < 99 && S->pieces[h.wall].hp < whole, "a crew mate's blast spares the crew, and the crew's wall is theirs to break: %.0f %.0f %.0f", (double)health(0), (double)health(1), (double)health(2));
    CHECK(S->bases[S->pieces[h.wall].base].heat > heat, "the house's own noise is heard");
    heal();
    S->pieces[h.wall].hp = whole;
    /* A fire somebody else lit at the wall */
    S->rules.pvp = 0;
    for (int raze = 0; raze < 2; raze++) {
        S->rules.raze = (u8)raze;
        projectile *fire = projectile_launch(S, &(projectile){ .from_player = 1, .owner = (u16)b, .damage_type = DMG_FIRE, .kind = PROJ_FIRE, .pos = v3_add(S->pieces[h.wall].pos, v3(0, 0.1f, -0.4f)), .damage = 30, .blast = 2.5f, .life = 4, .item = NONE16, .thrown = EMPTY_STACK });
        CHECK(fire != 0);
        run(3 * SECOND);
        CHECK(raze ? S->pieces[h.wall].hp < whole : S->pieces[h.wall].hp == whole, "fire with raze %d: wall %.0f of %.0f", raze, (double)S->pieces[h.wall].hp, (double)whole);
        if (fire) fire->used = 0;
    }
    /* The rule itself, for everything that can be the cause */
    for (int pvp = 0; pvp < 2; pvp++) for (int raze = 0; raze < 2; raze++) {
        S->rules.pvp = (u8)pvp; S->rules.raze = (u8)raze;
        CHECK(may_hurt(S, 1, 0) == pvp && may_hurt(S, 2, 0) == 0 && may_hurt(S, 0, 0) == 1 && may_hurt(S, NOBODY, 0) == 1 && may_hurt(S, NONE32, 0) == 1);
        CHECK(may_hurt(S, BY_PERSON | a, 1) == pvp && may_hurt(S, BY_PERSON | a, 2) == 0 && may_hurt(S, BY_PERSON | a, 0) == 0 && may_hurt(S, BY_PERSON | c, 0) == 0 && may_hurt(S, BY_PERSON | 4000, 1) == pvp);
        CHECK(may_break(S, 1, h.floor) == raze && may_break(S, 0, h.floor) == 1 && may_break(S, 2, h.floor) == 1 && may_break(S, NOBODY, h.floor) == 1 && may_break(S, BY_PERSON | b, h.floor) == raze && may_break(S, BY_PERSON | c, h.floor) == 1);
    }
    S->pieces[h.floor2].owner = NOBODY;
    S->rules.raze = 0;
    CHECK(may_break(S, 1, h.floor2) == 1, "ruins are anybody's to break");
    C.pieces[laser].power = power;
    sim_destroy(S);
    printf("  harm: turrets, spikes and mines follow pvp and spare the crew; fire and explosives leave another's wall alone unless raze is on; a stranger's noise brings no raid\n");
}

/* --- what is thrown down --- */

static int lying(u32 whose) { int n = 0; for (int i = 0; i < S->drop_top; i++) n += S->drops[i].used && S->drops[i].from == whose + 1; return n; }

static void test_litter(void) {
    const vec3 at = world(3, 40);
    const home h = house(0, at);
    const u32 a = person_of(S, 0), b = person_of(S, 1);
    /* The owner leaves a few things on the floor; a stranger empties pockets over them all day */
    inside(0, &h, h.wall);
    for (int k = 0; k < 3; k++) { memset(S->players[0].bag, 0, sizeof S->players[0].bag); for (int i = 0; i < BAG_SLOTS; i++) S->players[0].bag[i] = EMPTY_STACK; S->players[0].bag[0] = stack_make(&C, k, 1, 50); try(0, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 }); }
    CHECK(lying(a) == 3);
    stand(1, v3_add(at, v3(30, 0.05f, 60)), v3_add(at, v3(30, 1, 70)));
    int kinds = 0;
    for (int item = 3; item < C.item_count && kinds < 90; item++) {
        if (C.items[item].spoil_hours > 0) continue;
        for (int i = 0; i < BAG_SLOTS; i++) S->players[1].bag[i] = EMPTY_STACK;
        S->players[1].bag[0] = stack_make(&C, item, 1, 50);
        D.in[1].yaw = fmodf((float)kinds * 0.7f, 6.2f) - 3.1f;    /* all around, so that they make no pile */
        const refusal_reason r = try(1, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
        CHECK(r == REFUSE_NONE, "thing %d: reason %d, %s", kinds, r, told(S, 1));
        kinds++;
    }
    run(SECOND);
    CHECK(kinds == 90 && lying(b) == 64 && lying(a) == 3, "%d thrown down, %d of them lie there; the owner's %d", kinds, lying(b), lying(a));
    /* On somebody's floor a stranger's things lie a minute and a half. The owner's own stay, and so do a friend's */
    for (int i = 0; i < S->drop_top; i++) if (S->drops[i].from == b + 1) S->drops[i].used = 0;
    inside(1, &h, h.wall);
    for (int i = 0; i < BAG_SLOTS; i++) S->players[1].bag[i] = EMPTY_STACK;
    S->players[1].bag[0] = stack_make(&C, item_of("stone"), 20, 50);
    try(1, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    CHECK(lying(b) == 1);
    run(60 * SECOND);
    CHECK(lying(b) == 1 && lying(a) == 3);
    /* More of the same on the pile does not give it its hour back */
    int pile = -1;
    for (int i = 0; i < S->drop_top; i++) if (S->drops[i].used && S->drops[i].from == b + 1) pile = i;
    stand(1, v3(S->drops[pile].pos.x, S->players[1].body.pos.y, S->drops[pile].pos.z), piece_center(S, h.wall));
    S->players[1].bag[0] = stack_make(&C, item_of("stone"), 5, 50);
    try(1, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    CHECK(lying(b) == 1 && S->drops[pile].stack.count == 25, "one pile of %d", S->drops[pile].stack.count);
    run(35 * SECOND);
    CHECK(lying(b) == 0 && lying(a) == 3, "litter is gone, what the owner dropped lies there: %d and %d", lying(b), lying(a));
    /* And the other way round: a stranger's stone on the owner's pile takes no time from it */
    for (int i = 0; i < BAG_SLOTS; i++) S->players[0].bag[i] = EMPTY_STACK;
    S->players[0].bag[0] = stack_make(&C, item_of("stone"), 5, 50);
    inside(0, &h, h.wall);
    try(0, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    run(2 * SECOND);
    pile = -1;
    for (int i = 0; i < S->drop_top; i++) if (S->drops[i].used && S->drops[i].from == a + 1 && S->drops[i].stack.item == item_of("stone")) pile = i;
    CHECK(pile >= 0);
    stand(1, v3(S->drops[pile].pos.x, S->players[1].body.pos.y, S->drops[pile].pos.z), piece_center(S, h.wall));
    S->players[1].bag[0] = stack_make(&C, item_of("stone"), 5, 50);
    try(1, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    CHECK(S->drops[pile].stack.count == 10 && lying(b) == 0, "on the owner's pile: %d", S->drops[pile].stack.count);
    run(100 * SECOND);
    CHECK(S->drops[pile].used && S->drops[pile].stack.count == 10);
    sim_destroy(S);
    printf("  litter: 64 things of one person lie about at a time, and on another's floor for a minute and a half\n");
}

/* --- leaving and coming back --- */

static const u8 *key_of(int n) { static u8 k[8][32]; static int at; u8 *out = k[at++ % 8]; memset(out, 0, 32); out[0] = (u8)n; out[1] = (u8)(n >> 8); out[31] = 0x5a; return out; }
/* What differs between two states of one player, 0 when nothing that is theirs does */
static const char *differs(const player *x, const player *y) {
    return memcmp(x->bag, y->bag, sizeof x->bag) ? "bag" : memcmp(x->worn, y->worn, sizeof x->worn) ? "worn" : memcmp(x->known, y->known, sizeof x->known) ? "known" : memcmp(x->studied, y->studied, sizeof x->studied) ? "studied" :
           memcmp(x->skill, y->skill, sizeof x->skill) ? "skill" : memcmp(&x->stats, &y->stats, sizeof x->stats) ? "stats" : memcmp(x->id, y->id, sizeof x->id) ? "id" : x->insight != y->insight ? "insight" : x->life.health != y->life.health ? "health" :
           x->life.food != y->life.food ? "food" : x->life.dead != y->life.dead ? "dead" : x->bed_piece != y->bed_piece ? "bed" : x->person != y->person ? "person" : x->hotbar != y->hotbar ? "hotbar" : memcmp(&x->spawn, &y->spawn, sizeof x->spawn) ? "spawn" : 0;
}
static int gone_now(u32 who) { for (int i = 0; i < S->event_count; i++) if (S->events[i].kind == EV_PLAYER_GONE && S->events[i].who == who) return 1; return 0; }

static void test_logout(void) {
    const vec3 at = world(2, 41);
    const int bea = sim_player_join(S, key_of(7), "  Bea\t the  Brave ");
    CHECK(bea == 2 && player_active(S, 2) && !strcmp(S->people[person_of(S, 2)].name, "Bea the Brave") && !memcmp(S->players[2].id, key_of(7), 32));
    CHECK(sim_player_join(S, key_of(7), "Twice") == -1 && !strcmp(S->people[person_of(S, 2)].name, "Bea the Brave"), "nobody is in the world twice");
    const u32 b = person_of(S, 2);
    memset(S->players[2].known, 1, (size_t)C.research_count); S->players[2].cheats.build_free = 1;
    const u32 fire = put(2, "campfire", at, 0);
    S->players[2].cheats.build_free = 0;
    give(2, "plank", 17); give(2, "stone", 3);
    S->players[2].skill[SKILL_BUILDING] = 12; S->players[2].insight = 5; S->players[2].life.health = 77; S->players[2].life.food = 41;
    stand(2, v3_add(at, v3(3, 0.05f, 3)), at); stand(0, v3_add(at, v3(4.5f, 0.05f, 3)), v3_add(at, v3(3, 1, 3)));
    player kept = S->players[2];

    /* Leaving: the body stays for thirty seconds, deaf to its owner */
    sim_player_logout(S, 2);
    CHECK(player_active(S, 2) && S->players[2].leaving && S->players[2].vanish_at == S->tick + 30 * SECOND);
    D.in[2].move_z = -1; D.in[2].attack = 1;
    CHECK(try(2, (sim_cmd){ .kind = CMD_SORT_BAG }) == REFUSE_INDEX, "nobody speaks for a body left behind");
    run(SECOND);
    CHECK(v3_dist(S->players[2].body.pos, kept.body.pos) < 0.2f && S->players[2].swing == 0, "it does not walk or strike");
    /* In peace nobody can hurt it */
    const float before = S->players[2].life.health;
    player_damage(S, 2, 30, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0);
    CHECK(S->players[2].life.health == before && !S->players[2].fight_until);
    /* It lives on meanwhile (and gets hungry): what comes back is what vanished */
    int seen_gone = 0;
    const u64 left = S->tick;
    const u64 set = kept.vanish_at = S->players[2].vanish_at;
    while (player_active(S, 2) && S->tick < left + 2 * MINUTE) { tick(S, &D); seen_gone |= gone_now(2); }
    CHECK(!memcmp(S->players[2].bag, kept.bag, sizeof kept.bag) && !memcmp(S->players[2].known, kept.known, sizeof kept.known) && !memcmp(S->players[2].skill, kept.skill, sizeof kept.skill) && S->players[2].insight == kept.insight, "it vanishes with its things");
    kept = S->players[2];
    CHECK(!player_active(S, 2) && S->players[2].used && S->tick >= set && S->tick <= set + 1, "the slot is kept, the body goes at its tick: %llu, set %llu", (unsigned long long)S->tick, (unsigned long long)set);
    CHECK(S->tick > 0 && seen_gone && !S->players[2].leaving && S->people[b].slot == 2 && S->people[b].seen == S->tick - 1, "gone after thirty seconds, and everybody hears of it");
    CHECK(S->pieces[fire].owner == b && person_slot(S, b) == NOBODY && !sim_may(S, 0, fire, RIGHT_CHANGE), "what is theirs stays theirs while they are away");
    D.in[2] = (sim_input){ 0 };
    /* Coming back: exactly as they left */
    kept.online = 0;
    CHECK(sim_player_join(S, key_of(8), "Somebody else") == 3, "another key is another person");
    { const int back = sim_player_join(S, key_of(7), "Bea");
      const char *const what = differs(&S->players[2], &kept);
      CHECK(back == 2 && player_active(S, 2) && !what && v3_dist(S->players[2].body.pos, kept.body.pos) < 2, "back as they left: slot %d, %s differs, %.1f m away", back, what ? what : "nothing", (double)v3_dist(S->players[2].body.pos, kept.body.pos)); }
    CHECK(!strcmp(S->people[b].name, "Bea") && has(2, "plank") == 17 && S->players[2].skill[SKILL_BUILDING] == 12 && S->people[b].played >= 30 * SECOND && S->people[b].played < 31 * SECOND, "'%s', %d planks, skill %.0f, played %llu ticks", S->people[b].name, has(2, "plank"), (double)S->players[2].skill[SKILL_BUILDING], (unsigned long long)S->people[b].played);

    /* Leaving and coming back within the thirty seconds: the same body, nothing happened */
    sim_player_logout(S, 2);
    run(10 * SECOND);
    CHECK(sim_player_join(S, key_of(7), 0) == 2 && !S->players[2].leaving && !S->players[2].vanish_at && !strcmp(S->people[b].name, "Bea"));
    run(31 * SECOND);
    CHECK(player_active(S, 2));

    /* A fight: five minutes from the last blow before leaving. Blows after that keep nobody there a second longer */
    S->rules.pvp = 1;
    S->players[2].life.health = 100;
    player_damage(S, 2, 5, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0);
    CHECK(S->players[2].fight_until == S->tick + 5 * MINUTE && S->players[0].fight_until == S->tick + 5 * MINUTE && S->players[2].life.health < 100);
    run(60 * SECOND);
    sim_player_logout(S, 2);
    const u64 until = S->players[2].vanish_at;
    CHECK(until == S->players[2].fight_until && until == S->tick + 4 * MINUTE, "four minutes of the five are left");
    S->tick += 3 * MINUTE;
    for (int k = 0; k < 20; k++) { player_damage(S, 2, 1, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0); run(3); }
    CHECK(S->players[2].fight_until > until && S->players[2].vanish_at == until, "poked for ever: the fight goes on, the leaving does not wait");
    S->tick = until - 2;
    tick(S, &D);
    CHECK(player_active(S, 2));
    run(2);
    CHECK(!player_active(S, 2), "gone at the tick that was set when they left");
    /* Somebody who never fought leaves a fight-free world in thirty seconds, somebody whose fight is nearly over waits for that */
    CHECK(sim_player_join(S, key_of(7), 0) == 2);
    S->players[2].fight_until = S->tick + 10 * SECOND;
    sim_player_logout(S, 2);
    CHECK(S->players[2].vanish_at == S->tick + 30 * SECOND);
    CHECK(sim_player_join(S, key_of(7), 0) == 2);

    /* Killed while the body stands there: the grave stays, with their things, and they come back dead */
    for (int i = 0; i < BAG_SLOTS; i++) S->players[2].bag[i] = EMPTY_STACK;
    give(2, "plank", 9);
    S->players[2].life.health = 20;
    S->players[2].fight_until = 0;
    sim_player_logout(S, 2);
    player_damage(S, 2, 500, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0);
    CHECK(S->players[2].life.dead && player_active(S, 2));
    int grave = -1;
    for (int i = S->layout->loot_count; i < S->container_top; i++) if (S->containers[i].used && S->containers[i].kind == 2 && S->containers[i].owner == NONE32 && S->containers[i].player == b) grave = i;
    CHECK(grave >= 0 && slots_count(S->containers[grave].slot, CONTAINER_SLOTS, item_of("plank")) == 9 && has(2, "plank") == 0, "a grave with what they carried");
    S->tick = S->players[2].vanish_at;
    run(2);
    CHECK(!player_active(S, 2) && grave >= 0 && S->containers[grave].used, "the body goes, the grave stays");
    CHECK(sim_player_join(S, key_of(7), 0) == 2 && S->players[2].life.dead && try(2, (sim_cmd){ .kind = CMD_RESPAWN }) == REFUSE_NONE && !S->players[2].life.dead);
    S->rules.pvp = 0;

    /* A kick is at once, also for a body that lingers */
    sim_player_logout(S, 2);
    sim_player_leave(S, 2);
    CHECK(!player_active(S, 2) && !S->players[2].leaving && S->players[2].used);
    sim_player_logout(S, 2);
    CHECK(!S->players[2].leaving, "who is not there cannot leave");
    /* A key of nothing but zeros is no key: every such visitor is somebody new */
    const u8 none[32] = { 0 };
    const int x = sim_player_join(S, none, "Guest"), y = sim_player_join(S, none, "Guest");
    CHECK(x >= 0 && y >= 0 && x != y && person_of(S, (u32)x) != person_of(S, (u32)y));
    sim_destroy(S);
    printf("  leaving: the body stays 30 s, up to 5 minutes after a fight and not a tick longer; killed meanwhile leaves a grave; back exactly as they left\n");
}

/* --- the records of those who are away --- */

static void all_knowing(u32 who) { memset(S->players[who].known, 1, (size_t)C.research_count); S->players[who].cheats.build_free = 1; }

static void test_records(void) {
    const vec3 at = world(2, 42);
    const u8 none[32] = { 0 };
    for (int k = 1; k <= 125; k++) CHECK(sim_player_join(S, key_of(k), "Regular") == k + 1);
    CHECK(sim_player_join(S, none, "Guest") == 127 && S->player_top == MAX_PLAYERS && S->people_top == MAX_PLAYERS);
    CHECK(sim_player_join(S, key_of(200), "Late") == -1 && S->people_top == MAX_PLAYERS, "128 are in and nobody is away: full");
    /* A guest without a key founds a base, and somebody with a key builds most of it */
    const u32 guest = 127, mate = 2, g = person_of(S, guest), m = person_of(S, mate);
    all_knowing(guest); all_knowing(mate);
    const u32 f1 = put(guest, "foundation_wood", at, 0), f2 = put(guest, "foundation_wood", v3_add(at, v3(3, 0, 0)), 0);
    CHECK(crewdo(guest, CREW_CREATE, 0, "Wanderers") == REFUSE_NONE);
    join_crew(guest, mate);
    const u32 m1 = put(mate, "foundation_wood", v3_add(at, v3(6, 0, 0)), 0), m2 = put(mate, "wall_wood", v3_add(at, v3(6, 0, -1.5f)), 0), m3 = put(mate, "chest_wood", v3_add(at, v3(6, 0, 0.6f)), 0);
    CHECK(f1 != NONE32 && f2 != NONE32 && m1 != NONE32 && m2 != NONE32 && m3 != NONE32);
    const u32 base = S->pieces[f1].base;
    CHECK(S->pieces[m3].base == base && base_holder(S, base) == g && S->pieces[m1].owner == m && S->people[g].pieces == 2 && S->people[m].pieces == 3);

    /* A regular with things goes, then another, then the guest: while there is room nothing happens to them */
    for (int i = 0; i < BAG_SLOTS; i++) S->players[6].bag[i] = EMPTY_STACK;
    give(6, "plank", 11);
    S->players[6].skill[SKILL_BUILDING] = 9; S->players[6].insight = 4;
    const u32 p5 = person_of(S, 6), p6 = person_of(S, 7);
    const player kept = S->players[6];
    sim_player_leave(S, 6); run(3);
    sim_player_leave(S, 7); run(3);
    sim_player_leave(S, guest); run(3);
    CHECK(S->people[p5].slot == 6 && S->people[g].slot == guest && S->pieces[f1].owner == g && S->players[6].used && !S->players[6].online);
    /* Somebody new needs a slot: whoever has been away longest moves into their record, whole */
    CHECK(sim_player_join(S, key_of(200), "Late") == 6 && person_of(S, 6) == 128 && S->people[p5].used && S->people[p5].slot == NOBODY && person_slot(S, p5) == NOBODY, "the slot of the one longest away");
    CHECK(!differs(&S->people[p5].saved, &kept) && !strcmp(S->people[p5].name, "Regular") && !memcmp(S->people[p5].saved.id, key_of(5), 32), "kept: %s", differs(&S->people[p5].saved, &kept) ? differs(&S->people[p5].saved, &kept) : "all");
    CHECK(sim_player_join(S, key_of(201), "Later") == 7 && S->people[p6].slot == NOBODY && person_of(S, 7) == 129);
    /* The guest's slot is next. Nobody could come back for that record, so it is forgotten, and the base goes to whoever
     * built it with them, with the guest's part of it: no floor under the mate's wall is anybody's to take */
    const int newest = sim_player_join(S, key_of(202), "Latest");
    CHECK(newest == (int)guest && person_of(S, guest) == g && !strcmp(S->people[g].name, "Latest") && !S->people[g].crew && !S->people[g].pieces, "the record is somebody else's now: slot %d, '%s'", newest, S->people[g].name);
    CHECK(base_holder(S, base) == m && S->pieces[f1].owner == m && S->pieces[f2].owner == m && S->pieces[m1].owner == m && S->people[m].pieces == 5, "the base has an heir: holder %u, owners %u %u, %u pieces", base_holder(S, base), S->pieces[f1].owner, S->pieces[f2].owner, S->people[m].pieces);
    CHECK(crew_of(mate) && crew_of(mate)->founder == m && crew_of(mate)->count == 1 && !strcmp(crew_of(mate)->name, "Wanderers"));
    run(2);
    CHECK(S->pieces[f1].owner == m && S->people[m].pieces == 5 && !sim_may(S, guest, f1, RIGHT_CHANGE) && !sim_may(S, guest, m3, RIGHT_USE), "and the newcomer in the guest's old record has no part in it");
    CHECK(sim_player_join(S, key_of(203), "Nobody") == -1 && sim_player_join(S, key_of(5), 0) == -1, "full again, also for a regular");
    /* The regular comes back when somebody has gone: as they left */
    sim_player_leave(S, 7);
    CHECK(sim_player_join(S, key_of(5), 0) == 7 && person_of(S, 7) == p5 && S->people[p5].slot == 7 && !differs(&S->players[7], &kept) && has(7, "plank") == 11 && !S->people[p5].saved.used, "back from the record: %s", differs(&S->players[7], &kept) ? differs(&S->players[7], &kept) : "all there");
    CHECK(S->people[129].slot == NOBODY && S->people[129].saved.used && !strcmp(S->people[129].name, "Later"));

    /* The roster is full: 4096 records. Who built nothing goes first: without a key, then who played least, then who was
     * away longest. Keys cost nothing, and whoever built something is not pushed out by a flood of them */
    const int first = S->people_top;
    for (int i = first; i < MAX_PEOPLE; i++) {
        person *const q = &S->people[i];
        *q = (person){ .used = 1, .slot = NOBODY, .seen = 1000 + (u64)i, .played = 100000 + (u64)i };
        snprintf(q->name, NAME_SIZE, "Old %d", i);
        q->saved.used = 1; q->saved.person = (u16)i; q->saved.bed_piece = q->saved.open_container = q->saved.open_device = NONE32;
        memcpy(q->saved.id, key_of(1000 + i), 32);
    }
    S->people_top = MAX_PEOPLE;
    memset(S->people[3000].saved.id, 0, 32); S->people[3000].played = 99999999;
    S->people[3100].played = 0; S->people[3200].played = 0; S->people[3200].seen = 5;
    S->people[3300].played = 0; S->people[3300].seen = 1; S->people[3300].pieces = 1;
    /* Five regulars who built something go, to make room in the world */
    for (u32 slot = 10; slot < 15; slot++) { S->people[person_of(S, slot)].pieces = 1; sim_player_leave(S, slot); }
    const int order_[4] = { 3000, 3200, 3100, 129 };
    for (int k = 0; k < 4; k++) {
        const int slot = sim_player_join(S, key_of(300 + k), "New");
        CHECK(slot == 10 + k && person_of(S, (u32)slot) == (u32)order_[k] && !strcmp(S->people[order_[k]].name, "New") && S->people[order_[k]].slot == slot, "arrival %d takes record %u, slot %d", k, slot >= 0 ? person_of(S, (u32)slot) : 0, slot);
    }
    CHECK(S->people[3300].used && !strcmp(S->people[3300].name, "Old 3300") && S->people[9 + 1].used, "who built something stays");
    for (int i = 0; i < MAX_PEOPLE; i++) if (S->people[i].slot == NOBODY) S->people[i].pieces = 1;
    CHECK(sim_player_join(S, key_of(400), "Too many") == -1 && S->people[3300].used, "all who are left have built something: no room, and nobody is pushed out");
    CHECK(sim_player_join(S, key_of(13), 0) == 14 && !strcmp(S->people[person_of(S, 14)].name, "Regular"), "a regular still gets in");
    sim_destroy(S);
    printf("  records: 128 in the world, whoever is away longest moves into a record and comes back whole; of 4096 records those who built nothing make room\n");
}

static void to_minute(void) { S->tick = (S->tick / 3600 + 1) * 3600 - 1; run(3); }

static void test_decay(void) {
    const vec3 at = world(2, 43);
    const u32 a = (u32)sim_player_join(S, key_of(1), "Ann"), b = (u32)sim_player_join(S, key_of(2), "Bob"), c = (u32)sim_player_join(S, key_of(3), "Cy");
    CHECK(a == 2 && b == 3 && c == 4);
    all_knowing(a); all_knowing(b); all_knowing(c);
    const u32 pa = person_of(S, a), pb = person_of(S, b), pc = person_of(S, c);
    const vec3 far = v3_add(at, v3(80, 0, 0));
    const u32 a1 = put(a, "foundation_wood", at, 0), a2 = put(a, "wall_wood", v3_add(at, v3(0, 0, -1.5f)), 0);
    CHECK(crewdo(a, CREW_CREATE, 0, "Two") == REFUSE_NONE);
    join_crew(a, b);
    stand(a, v3_add(at, v3(-5, 0.05f, 5)), at);
    const u32 b1 = put(b, "foundation_wood", v3_add(at, v3(3, 0, 0)), 0), b2 = put(b, "chest_wood", v3_add(at, v3(3, 0, 0.6f)), 0);
    const u32 c1 = put(c, "foundation_wood", far, 0), c2 = put(c, "wall_wood", v3_add(far, v3(0, 0, -1.5f)), 0);
    CHECK(a1 != NONE32 && a2 != NONE32 && b1 != NONE32 && b2 != NONE32 && c1 != NONE32 && c2 != NONE32);
    give(c, "plank", 21);
    int world_pieces = 0;
    for (int i = 0; i < S->piece_top; i++) world_pieces += S->pieces[i].used && S->pieces[i].owner == NOBODY;
    CHECK(world_pieces >= 1, "the climate station is nobody's");
    sim_player_leave(S, a); sim_player_leave(S, b); sim_player_leave(S, c);
    /* Off, as a server comes: a year later all of it stands */
    CHECK(S->rules.decay == 0);
    S->tick += 365 * DAY;
    to_minute();
    CHECK(S->pieces[a1].owner == pa && S->pieces[c1].owner == pc && !S->people[pc].gone && S->pieces[c1].hp == C.pieces[S->pieces[c1].def].hp);
    /* Thirty days: Cy has not come for 31, Ann not for 40, but Bob of her crew was here five days ago */
    S->rules.decay = 30;
    S->people[pa].seen = S->tick - 40 * DAY; S->people[pb].seen = S->tick - 5 * DAY; S->people[pc].seen = S->tick - 31 * DAY;
    to_minute();
    CHECK(S->people[pc].gone && S->pieces[c1].owner == NOBODY && S->pieces[c2].owner == NOBODY && base_holder(S, S->pieces[c1].base) == NOBODY && !S->people[pc].pieces, "Cy's hut is a ruin");
    CHECK(!S->people[pa].gone && !S->people[pb].gone && S->pieces[a1].owner == pa && S->pieces[b1].owner == pb && base_holder(S, S->pieces[a1].base) == pa, "one who comes keeps the crew's base");
    /* A ruin is anybody's, and falls apart within a day; what is the world's does not */
    CHECK(sim_may(S, 0, c2, RIGHT_CHANGE) && !claim_problem(S, 0, v3_add(far, v3(3, 0, 0)), piece_of("foundation_wood")) && !sim_may(S, 0, a2, RIGHT_CHANGE));
    const float whole = C.pieces[S->pieces[c1].def].hp;
    run(4096);
    const float worn = whole - S->pieces[c1].hp;
    CHECK(worn > 0 && fabsf(worn - whole * 4096.0f / (float)DAY) < whole * 1e-4f && S->pieces[a1].hp == whole, "a round of 4096 ticks takes %.5f of it, of %.5f", (double)(worn / whole), 4096.0 / (double)DAY);
    S->pieces[c1].hp = whole * 0.0005f; S->pieces[c2].hp = 0.01f;
    run(4096);
    CHECK(!S->pieces[c1].used && !S->pieces[c2].used, "gone");
    int left = 0;
    for (int i = 0; i < S->piece_top; i++) left += S->pieces[i].used && S->pieces[i].owner == NOBODY && S->pieces[i].hp == C.pieces[S->pieces[i].def].hp;
    CHECK(left == world_pieces, "the world's own pieces do not wear: %d of %d whole", left, world_pieces);
    /* 26 days on nobody of the crew has come for a month either: first Ann's part, then Bob's, who was her heir for a moment */
    S->tick += 26 * DAY;
    to_minute();
    CHECK(S->people[pa].gone && S->people[pb].gone && S->pieces[a1].owner == NOBODY && S->pieces[b1].owner == NOBODY && S->pieces[b2].owner == NOBODY && base_holder(S, S->pieces[a1].base) == NOBODY && !S->people[pa].pieces && !S->people[pb].pieces,
          "owners %u %u %u, holder %u", S->pieces[a1].owner, S->pieces[b1].owner, S->pieces[b2].owner, base_holder(S, S->pieces[a1].base));
    /* Switched off again, ruins stay as they are */
    S->rules.decay = 0;
    const float hp = S->pieces[a1].hp;
    run(4096);
    CHECK(S->pieces[a1].used && S->pieces[a1].hp == hp);
    /* Who comes back after all finds no house, but is who they were, and may build again */
    CHECK(sim_player_join(S, key_of(3), 0) == (int)c && !S->people[pc].gone && has(c, "plank") == 21 && !claim_problem(S, c, far, piece_of("foundation_wood")));
    sim_destroy(S);
    printf("  decay: off unless the server wants it; then a base nobody of its crew visits for so many days is a ruin, anybody's, gone in a day\n");
}

/* --- what a server writes down --- */

static u8 *read_all(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) { *size = 0; return calloc(1, 1); }
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    rewind(f);
    u8 *data = malloc(*size + 1);
    if (!data || fread(data, 1, *size, f) != *size) exit(1);
    fclose(f);
    return data;
}
static void write_all(const char *path, const u8 *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, size, f) != size) exit(1);
    fclose(f);
}
static u32 crc_of(const u8 *d, size_t n) { u32 c = ~0u; while (n--) { c ^= *d++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (c & 1 ? 0xedb88320u : 0); } return ~c; }
/* Makes the sums right again, so that a changed file gets past them */
static void fix_sums(u8 *d, size_t size) {
    for (size_t at = 8; at + 12 <= size;) {
        u32 tag, n;
        memcpy(&tag, d + at, 4); memcpy(&n, d + at + 4, 4);
        if (n > size - at - 12) return;
        const u32 crc = crc_of(d + at + 12, n) ^ tag;
        memcpy(d + at + 8, &crc, 4);
        at += 12 + n;
    }
}
/* The chunks of a file whose tag is one of `tags` (four letters each), all of them when tags is 0 */
static int chunks_of(const u8 *d, size_t size, const char *tags, size_t *from, u32 *len, int max) {
    int n = 0;
    for (size_t at = 8; at + 12 <= size && n < max;) {
        u32 l;
        memcpy(&l, d + at + 4, 4);
        if (l > size - at - 12) break;
        int wanted = !tags;
        for (const char *t = tags; t && *t; t += 4) wanted |= !memcmp(t, d + at, 4);
        if (wanted && l) { from[n] = at + 12; len[n++] = l; }
        at += 12 + l;
    }
    return n;
}

/* Bits flipped, files cut short, and contents changed with the sums made right: a file is refused, or what it says is
 * mended into a world that can be played. Never a crash, never a state the rules cannot hold. */
static void damage(sim *s, const char *good_path, const char *tags, int rounds, const char *what) {
    char error[160];
    size_t n;
    u8 *const good = read_all(good_path, &n), *const bad = malloc(n + 1);
    enum { MOST = 4096 };
    size_t *const from = malloc(MOST * sizeof *from);
    u32 *const len = malloc(MOST * sizeof *len);
    if (!bad || !from || !len || !n) exit(1);
    const int some = chunks_of(good, n, tags, from, len, MOST), all = chunks_of(good, n, 0, from + some, len + some, MOST - some);
    CHECK(some > 0 && all > 0, "%s has such chunks", good_path);
    rng r = rng_seed(11);
    const char *const path = "build/tests/rules_bad.sav";
    driver idle = { 0 };
    int accepted = 0, refused = 0;
    for (int i = 0; i < rounds / 4; i++) {
        memcpy(bad, good, n);
        if (i % 2) bad[rng_below(&r, (u32)n)] ^= (u8)(1 << rng_below(&r, 8));
        write_all(path, bad, i % 2 ? n : rng_below(&r, (u32)n));
        if (sim_load(s, path, error, sizeof error) != -1) { printf("a damaged %s was accepted\n", what); g_fails++; }
    }
    const double start = now_ms();
    for (int i = 0; i < rounds && now_ms() - start < 25000; i++) {
        memcpy(bad, good, n);
        const int k = i % 4 ? (int)rng_below(&r, (u32)some) : some + (int)rng_below(&r, (u32)all);     /* mostly where people are written */
        for (u32 hits = 1 + rng_below(&r, 5); hits; hits--) {
            const size_t at = from[k] + rng_below(&r, len[k]);
            const u32 how = rng_below(&r, 4);
            if (how == 0) bad[at] = (u8)rng_u32(&r);
            else if (how == 1) bad[at] ^= (u8)(1 << rng_below(&r, 8));
            else if (how == 2) bad[at] = rng_below(&r, 2) ? 0xff : 0;
            else for (size_t j = at; j < at + 4 && j < from[k] + len[k]; j++) bad[j] = rng_below(&r, 2) ? 0xff : (u8)rng_u32(&r);
        }
        fix_sums(bad, n);
        write_all(path, bad, n);
        if (sim_load(s, path, error, sizeof error)) { refused++; continue; }
        accepted++;
        /* What was let in holds: everybody named exists, and the world goes on */
        for (int p = 0; p < s->people_top; p++) {
            const person *const q = &s->people[p];
            if (!q->used) continue;
            CHECK(q->slot == NOBODY || (q->slot < MAX_PLAYERS && s->players[q->slot].used && s->players[q->slot].person == p), "a person and their slot");
            CHECK(!q->crew || (q->crew <= MAX_CREWS && s->crews[q->crew - 1].used), "a person and their crew");
            CHECK(!memchr(q->name, '\n', NAME_SIZE) && memchr(q->name, 0, NAME_SIZE), "a name");
        }
        for (int w = 0; w < s->player_top; w++) CHECK(!s->players[w].used || (s->players[w].person < MAX_PEOPLE && s->people[s->players[w].person].used && s->people[s->players[w].person].slot == w), "a slot and its person");
        for (int p = 0; p < s->piece_top; p++) CHECK(!s->pieces[p].used || s->pieces[p].owner == NOBODY || (s->pieces[p].owner < MAX_PEOPLE && s->people[s->pieces[p].owner].used), "a piece and its owner");
        for (int c = 0; c < MAX_CREWS; c++) {
            const crew *const k2 = &s->crews[c];
            if (!k2->used) continue;
            CHECK(k2->count >= 1 && k2->count <= CREW_SIZE && s->people[k2->founder].used && s->people[k2->founder].crew == c + 1, "a crew and its founder");
            for (int m = 0; m < k2->count; m++) CHECK(k2->member[m] < MAX_PEOPLE && s->people[k2->member[m]].used && s->people[k2->member[m]].crew == c + 1, "a crew and its members");
        }
        for (int t = 0; t < 3; t++) tick(s, &idle);
        if (s->rules.online && i % 8 == 0) {                        /* and people come and go in it */
            u8 key[32] = { (u8)i, (u8)(i >> 8), 3 };
            const int slot = sim_player_join(s, key, "After");
            if (slot >= 0) { sim_player_logout(s, (u32)slot); tick(s, &idle); sim_player_leave(s, (u32)slot); }
            for (int w = 0; w < s->player_top; w++) if (s->players[w].used && !s->players[w].online && rng_below(&r, 4) == 0) sim_player_return(s, (u32)w);
            for (int t = 0; t < 3; t++) tick(s, &idle);
        }
    }
    printf("  %s: %d changed files with good sums refused, %d let in and played\n", what, refused, accepted);
    CHECK(accepted + refused > rounds / 8, "the machine is too busy for this test: %d files", accepted + refused);
    CHECK(sim_load(s, good_path, error, sizeof error) == 0, "%s", error);
    free(good); free(bad); free(from); free(len);
}

/* Where two worlds that should be one differ first, for a failure that says more than two numbers */
static const char *apart(const sim *x, const sim *y) {
    static char out[160];
#define DIFF(f) (memcmp(&p->f, &q->f, sizeof p->f) != 0)
#define SAY(...) do { snprintf(out, sizeof out, __VA_ARGS__); return out; } while (0)
    if (x->tick != y->tick || x->time != y->time || x->rng.state != y->rng.state) SAY("tick, time or dice");
    if (x->player_top != y->player_top || x->people_top != y->people_top || x->piece_top != y->piece_top || x->device_top != y->device_top || x->drop_top != y->drop_top || x->container_top != y->container_top || x->projectile_top != y->projectile_top) SAY("how many there are of something");
    for (int i = 0; i < x->player_top; i++) {
        const player *const p = &x->players[i], *const q = &y->players[i];
        if (DIFF(used) || DIFF(online) || DIFF(person) || DIFF(leaving) || DIFF(vanish_at) || DIFF(fight_until) || DIFF(since) || DIFF(unstuck_at)) SAY("player %d: used %d online %d person %d leaving %d vanish %d fight %d since %d unstuck %d", i, DIFF(used), DIFF(online), DIFF(person), DIFF(leaving), DIFF(vanish_at), DIFF(fight_until), DIFF(since), DIFF(unstuck_at));
        if (differs(p, q)) SAY("player %d: %s", i, differs(p, q));
        if (DIFF(body.pos) || DIFF(body.vel) || DIFF(yaw) || DIFF(pitch) || DIFF(life.stamina) || DIFF(life.water) || DIFF(life.body_temp) || DIFF(life.wetness) || DIFF(life.sleeping) || DIFF(swing) || DIFF(craft) || DIFF(fall_speed))
            SAY("player %d: pos %d vel %d look %d stamina %d water %d temp %d wet %d sleeping %d swing %d craft %d fall %d", i, DIFF(body.pos), DIFF(body.vel), DIFF(yaw) || DIFF(pitch), DIFF(life.stamina), DIFF(life.water), DIFF(life.body_temp), DIFF(life.wetness), DIFF(life.sleeping), DIFF(swing), DIFF(craft), DIFF(fall_speed));
    }
    for (int i = 0; i < x->people_top; i++) {
        const person *const p = &x->people[i], *const q = &y->people[i];
        if (DIFF(used) || DIFF(gone) || DIFF(slot) || DIFF(name) || DIFF(crew) || DIFF(invite) || DIFF(grace_crew) || DIFF(grace_person) || DIFF(rights) || DIFF(seen) || DIFF(played) || DIFF(joined) || DIFF(invited) || DIFF(grace_until) || DIFF(unstuck) || DIFF(pieces) || DIFF(devices))
            SAY("person %d: used %d gone %d slot %d name %d crew %d invite %d grace %d rights %d seen %d played %d joined %d counts %d", i, DIFF(used), DIFF(gone), DIFF(slot), DIFF(name), DIFF(crew), DIFF(invite), DIFF(grace_crew) || DIFF(grace_person) || DIFF(grace_until), DIFF(rights), DIFF(seen), DIFF(played), DIFF(joined) || DIFF(invited), DIFF(pieces) || DIFF(devices));
        if (p->used && p->slot == NOBODY && differs(&p->saved, &q->saved)) SAY("record %d: %s", i, differs(&p->saved, &q->saved));
    }
    for (int i = 0; i < MAX_CREWS; i++) if (memcmp(&x->crews[i], &y->crews[i], sizeof x->crews[i])) SAY("crew %d", i);
    for (int i = 0; i < MAX_BASES; i++) { const base_state *const p = &x->bases[i], *const q = &y->bases[i]; if (DIFF(used) || (p->used && (DIFF(holder) || DIFF(changed) || DIFF(raid) || DIFF(who) || DIFF(heat) || DIFF(timer)))) SAY("base %d: holder %d changed %d raid %d who %d heat %d timer %d", i, DIFF(holder), DIFF(changed), DIFF(raid), DIFF(who), DIFF(heat), DIFF(timer)); }
    for (int i = 0; i < x->piece_top; i++) { const piece *const p = &x->pieces[i], *const q = &y->pieces[i]; if (DIFF(used) || (p->used && (DIFF(def) || DIFF(open) || DIFF(on) || DIFF(device) || DIFF(owner) || DIFF(lock) || DIFF(base) || DIFF(hp)))) SAY("piece %d: used %d open %d on %d device %d owner %d lock %d base %d hp %d", i, DIFF(used), DIFF(open), DIFF(on), DIFF(device), DIFF(owner), DIFF(lock), DIFF(base), DIFF(hp)); }
    for (int i = 0; i < x->device_top; i++) { const device *const p = &x->devices[i], *const q = &y->devices[i]; if (DIFF(used) || (p->used && (DIFF(active) || DIFF(user) || DIFF(held) || DIFF(stored) || DIFF(fuel) || DIFF(progress) || DIFF(timer) || DIFF(temperature) || DIFF(queue)))) SAY("device %d (kind %d): active %d user %d held %d stored %d fuel %d progress %d timer %d heat %d queue %d", i, p->kind, DIFF(active), DIFF(user), DIFF(held), DIFF(stored), DIFF(fuel), DIFF(progress), DIFF(timer), DIFF(temperature), DIFF(queue)); }
    for (int i = 0; i < x->link_top; i++) if (x->links[i].used != y->links[i].used) SAY("cable %d", i);
    for (int i = 0; i < x->container_top; i++) { const container *const p = &x->containers[i], *const q = &y->containers[i]; if (DIFF(used) || (p->used && (DIFF(kind) || DIFF(owner) || DIFF(player) || DIFF(slot)))) SAY("container %d: used %d kind %d owner %d person %d slots %d", i, DIFF(used), DIFF(kind), DIFF(owner), DIFF(player), DIFF(slot)); }
    for (int i = 0; i < x->drop_top; i++) { const drop *const p = &x->drops[i], *const q = &y->drops[i]; if (DIFF(used) || (p->used && (DIFF(stack) || DIFF(from) || DIFF(pos) || DIFF(age)))) SAY("drop %d: used %d stack %d from %d pos %d age %d", i, DIFF(used), DIFF(stack), DIFF(from), DIFF(pos), DIFF(age)); }
    for (int i = 0; i < x->layout->node_count; i++) if (x->nodes[i].hp != y->nodes[i].hp || x->nodes[i].respawn != y->nodes[i].respawn || x->nodes[i].gone != y->nodes[i].gone) SAY("tree or rock %d", i);
    if (memcmp(x->climate_by, y->climate_by, sizeof x->climate_by) || memcmp(&x->weather, &y->weather, sizeof x->weather)) SAY("climate or weather");
    return sim_hash(x) == sim_hash(y) ? "nothing" : "something this test does not look at";
#undef DIFF
#undef SAY
}

static void test_saved(void) {
    const vec3 at = world(3, 44);
    const u8 none[32] = { 0 };
    char error[160];
    /* A server in the middle of its life: a house, a crew, locks, work at a bench, somebody leaving after a fight,
     * somebody killed while leaving, an invitation in the air, a part in the climate station, and the world so full that
     * one regular lives in a record */
    const home h = house(0, at);
    pair(0, 1, "Keepers");
    inside(0, &h, h.chest);
    CHECK(lock(0, h.chest, LOCK_ALL) == REFUSE_NONE);
    inside(0, &h, h.bench);
    CHECK(lock(0, h.bench, LOCK_ALL) == REFUSE_NONE);
    stock(2, 4);
    stand(2, v3_add(at, v3(2.2f, 0.05f, 0.2f)), piece_center(S, h.bench));
    const u32 dev = S->pieces[h.bench].device;
    CHECK(use(2, h.bench) == REFUSE_NONE && craft_at(2, dev, 2) == REFUSE_NONE && station_user(S, dev) == person_of(S, 2));
    at_piece(1, h.bed, -0.9f, 0.3f);
    lock(0, h.bed, LOCK_CREW);
    CHECK(use(1, h.bed) == REFUSE_NONE && S->players[1].bed_piece == h.bed, "%s", told(S, 1));
    for (int k = 1; k <= 124; k++) CHECK(sim_player_join(S, key_of(k), k == 1 ? "Bea" : k == 2 ? "Cal" : "Regular") == k + 2);
    CHECK(sim_player_join(S, none, "Guest") == 127);
    const u32 bea = 3, cal = 4, dee = 5;
    all_knowing(bea);
    CHECK(put(bea, "campfire", v3_add(at, v3(64, 0, 0)), 0) != NONE32);
    for (int i = 0; i < BAG_SLOTS; i++) S->players[dee].bag[i] = EMPTY_STACK;
    give(dee, "plank", 19); S->players[dee].skill[SKILL_BUILDING] = 7;
    const u32 pd = person_of(S, dee);
    const player kept = S->players[dee];
    sim_player_leave(S, dee);
    run(2);
    CHECK(sim_player_join(S, key_of(500), "Newcomer") == (int)dee && S->people[pd].slot == NOBODY && S->people[pd].saved.used, "one regular lives in a record");
    S->rules.pvp = 1; S->rules.decay = 30;
    player_damage(S, bea, 5, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0);
    sim_player_logout(S, bea);
    give(cal, "plank", 9);
    sim_player_logout(S, cal);
    player_damage(S, cal, 500, DMG_BLUNT, S->players[0].body.pos, 0, HARM_NONE, 0);
    CHECK(S->players[cal].life.dead && S->players[bea].leaving && S->players[bea].vanish_at > S->tick + 4 * MINUTE);
    CHECK(crewdo(0, CREW_INVITE, 6, 0) == REFUSE_NONE && S->people[person_of(S, 6)].invite);
    S->climate_stage = 1;
    S->climate_by[0] = (typeof(S->climate_by[0])){ .person = (u16)(person_of(S, 1) + 1), .name = "Second", .tick = S->tick };
    inside(0, &h, h.wall);
    for (int i = 0; i < BAG_SLOTS; i++) S->players[0].bag[i] = EMPTY_STACK;
    S->players[0].bag[0] = stack_make(&C, item_of("stone"), 5, 50);
    try(0, (sim_cmd){ .kind = CMD_DROP_STACK, .a = 0 });
    run(20);

    const u64 hash = sim_hash(S);
    CHECK(sim_save(S, SAVE) == 0 && sim_hash(S) == hash);
    /* A server saves from a copy, on another thread, into memory that held anything before */
    {
        sim *const copy = malloc(sizeof *copy);
        if (!copy) exit(1);
        memset(copy, 0xa5, sizeof *copy);
        sim_copy_state(S, copy);
        CHECK(sim_hash(copy) == hash && sim_save(copy, SAVE ".copy") == 0);
        size_t n = 0, m = 0;
        u8 *const x = read_all(SAVE, &n), *const y = read_all(SAVE ".copy", &m);
        CHECK(n > 0 && n == m && !memcmp(x, y, n), "the copy gives the same file: %zu and %zu bytes", n, m);
        free(x); free(y); free(copy);
        remove(SAVE ".copy");
    }
    sim *const first = S;
    sim *const t = world_flat(44);
    CHECK(sim_load(t, SAVE, error, sizeof error) == 0 && sim_hash(t) == hash, "%s: %s", error, apart(first, t));
    CHECK(t->rules.online && t->rules.pvp && t->rules.decay == 30 && t->people_top == first->people_top && t->player_top == MAX_PLAYERS);
    S = t;
    CHECK(crew_of(0) && crew_of(1) == crew_of(0) && !strcmp(crew_of(0)->name, "Keepers") && crew_of(0)->founder == person_of(S, 0) && crew_of(0)->count == 2);
    CHECK(S->pieces[h.chest].lock == LOCK_ALL && S->pieces[h.bed].lock == LOCK_CREW && S->pieces[h.wall].lock == LOCK_CREW && S->pieces[h.wall].owner == person_of(S, 0) && base_holder(S, S->pieces[h.wall].base) == person_of(S, 0));
    CHECK(station_user(S, dev) == person_of(S, 2) && S->devices[dev].queue[0].who == person_of(S, 2) && S->players[1].bed_piece == h.bed && S->devices[S->pieces[h.bed].device].user == person_of(S, 1) + 1);
    CHECK(S->people[pd].used && S->people[pd].slot == NOBODY && !differs(&S->people[pd].saved, &kept) && !strcmp(S->people[pd].name, "Regular") && !memcmp(S->people[pd].saved.id, key_of(3), 32), "the record: %s", differs(&S->people[pd].saved, &kept) ? differs(&S->people[pd].saved, &kept) : "whole");
    CHECK(S->players[bea].leaving && S->players[bea].vanish_at == first->players[bea].vanish_at && S->players[bea].fight_until == first->players[bea].fight_until && S->players[cal].life.dead && S->players[cal].leaving);
    CHECK(S->people[person_of(S, 6)].invite && S->climate_by[0].person == person_of(S, 1) + 1 && !strcmp(S->climate_by[0].name, "Second") && lying(person_of(S, 0)) == 1);
    int grave = 0;
    for (int i = S->layout->loot_count; i < S->container_top; i++) grave += S->containers[i].used && S->containers[i].kind == 2 && S->containers[i].owner == NONE32 && S->containers[i].player == person_of(S, cal);
    CHECK(grave == 1, "the grave is still Cal's");
    /* Both go on alike: the one that was saved and the one that was loaded. The order of physics bodies is not saved
     * and shifts contacts by a hair, so the running one gets fresh bodies too (as in test_save) */
    sim_rebuild(first);
    driver quiet_ = { 0 };
    for (int i = 0; i < 5 * SECOND; i++) { tick(first, &quiet_); tick(t, &quiet_); }
    CHECK(sim_hash(first) == sim_hash(t), "five seconds later: %s", apart(first, t));
    for (int i = 0; i < 2; i++) {
        sim *const w = i ? t : first;
        CHECK(sim_player_join(w, key_of(3), 0) == -1, "full");
        sim_player_leave(w, 9);
        CHECK(sim_player_join(w, key_of(3), 0) == 9 && !differs(&w->players[9], &kept));
        for (int k = 0; k < 20; k++) tick(w, &quiet_);
    }
    CHECK(sim_hash(first) == sim_hash(t), "and after the regular came back from the record: %s", apart(first, t));
    sim_destroy(first);

    /* The same file, damaged */
    damage(S, SAVE, "PERSCREW", 240, "a server's save");
    sim_destroy(S);

    /* A server's save of version 2, before there were persons, crews or locks: everybody is the person of their slot,
     * who built in one base are a crew, beds are private, nothing decays. tests/players_v2.sav was written by the
     * game as it was then (commit d881e7e): a flat world of seed 77, pvp on. Player 0 (no key) built pieces 1 to 4
     * (floor, wall, crate, bed), player 1 (key 0x41...) 5 to 7 (floor, crate, bed) in the same base, each sleeps in
     * their bed; player 2 (key 0x42...) built a campfire (8) 80 m away, carries 13 planks, and is away. */
    {
        size_t n = 0;
        u8 *const head = read_all("tests/players_v2.sav", &n);
        CHECK(n > 8 && head[4] == 2 && !head[5] && !head[6] && !head[7], "tests/players_v2.sav has to stay a version 2 file");
        free(head);
    }
    S = world_flat(77);
    memset(&D, 0, sizeof D);
    CHECK(sim_load(S, "tests/players_v2.sav", error, sizeof error) == 0, "%s", error);
    CHECK(S->rules.online && S->rules.pvp && !S->rules.decay && S->player_top == 3 && S->people_top == 3 && S->piece_top == 9);
    for (u32 w = 0; w < 3; w++) CHECK(S->people[w].used && S->people[w].slot == w && S->players[w].person == w);
    CHECK(S->players[0].online && S->players[1].online && !S->players[2].online && S->players[1].id[0] == 0x41 && S->players[2].id[31] == 0x42);
    run(2);
    CHECK(crew_of(0) && crew_of(0) == crew_of(1) && crew_of(0)->founder == 0 && crew_of(0)->count == 2 && !strcmp(crew_of(0)->name, "Crew 1") && !S->people[2].crew, "who shared a base are a crew");
    CHECK(base_holder(S, S->pieces[1].base) == 0 && S->pieces[1].owner == 0 && S->pieces[5].owner == 1 && S->pieces[6].owner == 1 && S->pieces[5].base == S->pieces[1].base && base_holder(S, S->pieces[8].base) == 2 && S->pieces[8].owner == 2);
    CHECK(S->pieces[4].lock == LOCK_PRIVATE && S->pieces[7].lock == LOCK_PRIVATE && S->pieces[3].lock == LOCK_CREW && S->players[0].bed_piece == 4 && S->players[1].bed_piece == 7 && S->devices[S->pieces[7].device].user == 2);
    CHECK(sim_may(S, 1, 3, RIGHT_USE) && sim_may(S, 0, 6, RIGHT_CHANGE) && !sim_may(S, 0, 7, RIGHT_USE) && S->people[0].pieces == 4 && S->people[1].pieces == 3 && S->people[2].pieces == 1);
    u8 key[32];
    memset(key, 0x42, 32);
    CHECK(sim_player_join(S, key, "Third") == 2 && has(2, "plank") == 13 && S->players[2].skill[SKILL_BUILDING] == 6 && !strcmp(S->people[2].name, "Third"), "the one who was away comes back by their key");
    run(SECOND);
    CHECK(sim_save(S, SAVE) == 0 && sim_load(S, SAVE, error, sizeof error) == 0 && crew_of(0) && S->people_top == 3, "and it is saved as version 4: %s", error);
    damage(S, "tests/players_v2.sav", "PLR2PLYRPIEC", 160, "a version 2 save");
    sim_destroy(S);

    /* A save of version 3, before anybody had a look or was seen doing something (commit 910ace0): flat world of seed 78, pvp
     * on, a night. Player 0 (no key) and 1 (key 0x51...) are the crew "Old hands"; pieces 1 a floor, 2 a chair of player 0's,
     * 3 a bed roll in which player 1 sleeps; player 2 (key 0x52...) is away with 13 planks. */
    {
        size_t n = 0;
        u8 *const head = read_all("tests/players_v3.sav", &n);
        CHECK(n > 8 && head[4] == 3 && !head[5] && !head[6] && !head[7], "tests/players_v3.sav has to stay a version 3 file");
        free(head);
    }
    S = world_flat(78);
    memset(&D, 0, sizeof D);
    CHECK(sim_load(S, "tests/players_v3.sav", error, sizeof error) == 0, "%s", error);
    CHECK(S->rules.online && S->rules.pvp && S->player_top == 3 && S->piece_top == 4 && S->players[1].life.sleeping && S->players[1].bed_piece == 3 && crew_of(0) && crew_of(0) == crew_of(1) && !strcmp(crew_of(0)->name, "Old hands"));
    for (u32 w = 1; w < 3; w++) { memset(key, 0x50 + (int)w, 32); CHECK(!memcmp(S->players[w].id, key, 32) && S->players[w].look == sim_look_of(key), "player %u gets the look of their key", w); }
    CHECK(S->players[0].look && S->players[0].look != S->players[1].look && !S->players[0].doing && !S->players[1].doing && !S->players[2].doing && !S->players[1].seat);
    run(2);
    CHECK(S->players[1].life.sleeping && S->players[1].doing == DOING_LIE && S->players[1].doing_arg == 1 && S->players[1].seat == 4, "who slept lies in the bed now");
    CHECK(sim_player_join(S, key, "Away") == 2 && has(2, "plank") == 13 && S->players[2].look == sim_look_of(key));
    S->players[2].look = look_make(look_of(1234567));                                      /* an admin's doing: kept */
    const player was[2] = { S->players[1], S->players[2] };
    const u64 as = sim_hash(S);
    CHECK(sim_save(S, SAVE) == 0 && sim_load(S, SAVE, error, sizeof error) == 0 && sim_hash(S) == as, "%s", error);
    CHECK(S->players[1].doing == DOING_LIE && S->players[1].seat == 4 && S->players[1].doing_since == was[0].doing_since && v3_dist(S->players[1].stood, was[0].stood) == 0 && S->players[2].look == look_make(look_of(1234567)));
    damage(S, "tests/players_v3.sav", "PERSCREWPIEC", 160, "a version 3 save");
    sim_destroy(S);

    /* And the single player game of version 1 */
    u64 seed = 0;
    CHECK(save_peek("tests/replay_v1.sav", &seed, 0, 0, 0) == 0);
    S = sim_create(&C, seed, MAP_REGION, 0);
    /* That file is from a game with other pieces and creatures, and every load says so a dozen times: not here,
     * unless RULES_LOUD is set (which is how to see what a sanitizer has to say about a crash in this part) */
    fflush(stdout); fflush(stderr);
    const int err = dup(2), nowhere = getenv("RULES_LOUD") ? -1 : open("/dev/null", O_WRONLY);
    if (nowhere >= 0) dup2(nowhere, 2);
    CHECK(sim_load(S, "tests/replay_v1.sav", error, sizeof error) == 0 && !S->rules.online && S->people[0].used && S->people[0].slot == 0 && S->people_top == 1, "%s", error);
    int mine = 0;
    for (int i = 0; i < S->piece_top; i++) mine += S->pieces[i].used && S->pieces[i].owner == 0;
    sim_go_online(S);
    memset(S->players[0].id, 0x77, 32);
    const int friend_ = sim_player_join(S, key_of(9), "Friend");
    CHECK(friend_ == 1 && mine > 0 && S->people[0].pieces == (u32)mine && !S->people[1].pieces, "hosted: the owner is person 0 with their %d pieces, a friend joins", mine);
    for (int i = 0; i < S->piece_top; i++) if (S->pieces[i].used && S->pieces[i].owner == 0) { CHECK(sim_may(S, 0, (u32)i, RIGHT_CHANGE) && !sim_may(S, 1, (u32)i, RIGHT_CHANGE)); break; }
    damage(S, "tests/replay_v1.sav", "PLYRKNOWPIEC", 120, "a version 1 save");
    fflush(stderr);
    if (nowhere >= 0) { dup2(err, 2); close(nowhere); }
    close(err);
    sim_destroy(S);
    printf("  saved: persons, crews, locks, records, bodies that linger and their graves come back as they were; versions 1 to 3 load\n");
}

int main(void) {
    setvbuf(stdout, 0, _IOLBF, 0);               /* what was said before a crash is worth reading */
    if (content_load(&C, "common/data")) { printf("%s\n", C.error); return 1; }
    const char *const only = getenv("RULES_ONLY");        /* one of them alone, while working on it */
#define RUN(name) if (!only || !strcmp(only, #name)) test_##name()
    RUN(names);
    RUN(crews);
    RUN(rights);
    RUN(parting);
    RUN(same_tick);
    RUN(claims);
    RUN(builder);
    RUN(stations);
    RUN(stock);
    RUN(harm);
    RUN(litter);
    RUN(logout);
    RUN(records);
    RUN(decay);
    RUN(saved);
    remove(SAVE); remove(SAVE ".1"); remove(SAVE ".2"); remove(SAVE ".3");
    printf("rules: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
