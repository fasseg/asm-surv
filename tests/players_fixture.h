/* Worlds with many players for test_players.c and test_check.c: the game's real content, on flat ground where a
 * test wants to build, and on the generated world where it wants everything at once. */
#pragma once
#include "sim/sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int g_fails;
#define CHECK(c, ...) do { if (!(c)) { printf("%s:%d: %s ", __FILE__, __LINE__, #c); printf(" " __VA_ARGS__); printf("\n"); g_fails++; } } while (0)

static content C;
static terrain *g_real;                    /* generated once, copied for every world on it */
enum { REAL_SEED = 20 };

static sim *world_flat(u64 seed) {
    terrain *t = calloc(1, sizeof *t);
    if (!t) exit(1);
    t->seed = seed;
    for (int i = 0; i < TERRAIN_N * TERRAIN_N; i++) { t->height[i] = 20; t->splat[i] = 15u << 4 * GROUND_GRASS; t->biome[i] = BIOME_FOREST; }
    return sim_create_on(&C, seed, t);
}
[[maybe_unused]] static sim *world_real(void) {
    if (!g_real) {
        sim *first = sim_create(&C, REAL_SEED, MAP_REGION, 0);
        g_real = malloc(sizeof *g_real);
        memcpy(g_real, first->ground, sizeof *g_real);
        sim_destroy(first);
    }
    terrain *t = malloc(sizeof *t);
    memcpy(t, g_real, sizeof *t);
    return sim_create_on(&C, REAL_SEED, t);
}
/* Online, with `count` players in all */
static void crowd(sim *s, int count) {
    sim_go_online(s);
    for (int i = 1; i < count; i++) CHECK(sim_player_add(s) == i);
}

static vec3 ground_at(const sim *s, float x, float z) { return v3(x, terrain_height(s->ground, x, z), z); }
static void put_player(sim *s, u32 who, float x, float z) {
    s->players[who].body.pos = ground_at(s, x, z);
    s->players[who].body.vel = v3(0, 0, 0);
}
/* The nearest place to (x, z) with nothing of the world within `room` metres: no tree, rock, crate or ruin */
[[maybe_unused]] static vec3 clearing(const sim *s, float x, float z, float space) {
    const world_layout *w = s->layout;
    for (int i = 0; i < 4000; i++) {
        const float r = 3.0f * sqrtf((float)i), a = (float)i * 2.399963f, px = x + r * cosf(a), pz = z + r * sinf(a);
        int taken = 0;
        for (int k = 0; k < w->node_count && !taken; k++) taken = hypotf(w->nodes[k].pos.x - px, w->nodes[k].pos.z - pz) < space;
        for (int k = 0; k < w->loot_count && !taken; k++) taken = hypotf(w->loot[k].pos.x - px, w->loot[k].pos.z - pz) < space;
        for (int k = 0; k < w->poi_count && !taken; k++) taken = hypotf(w->pois[k].pos.x - px, w->pois[k].pos.z - pz) < space + w->pois[k].radius;
        if (!taken) return ground_at(s, px, pz);
    }
    printf("no clearing near %.0f %.0f\n", (double)x, (double)z);
    exit(1);
}
static int item_of(const char *id) { const int i = content_find_item(&C, id); if (i < 0) { printf("no item %s\n", id); exit(1); } return i; }
static int piece_of(const char *id) { const int i = content_find_piece(&C, id); if (i < 0) { printf("no piece %s\n", id); exit(1); } return i; }
[[maybe_unused]] static int creature_of(const char *id) { const int i = content_find_creature(&C, id); if (i < 0) { printf("no creature %s\n", id); exit(1); } return i; }

/* --- one tick for everybody --- */
typedef struct driver { rng r; sim_input in[MAX_PLAYERS]; sim_cmd cmd[MAX_PLAYERS * 2]; int n; u64 kinds; u32 every; } driver;   /* every: ticks per order of one player, 0 = 5 */
#define ALL_KINDS (~0ull)
#define KIND(k) (1ull << (k))
#define NO_SLOTS { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 }

static int refusals[16], refusals_early;
static void tick(sim *s, driver *d) {
    sim_tick(s, d->in, MAX_PLAYERS, d->cmd, d->n);
    d->n = 0;
    for (int i = 0; i < s->refusal_count; i++) { refusals[s->refusals[i].reason & 15]++; refusals_early += !s->refusals[i].late; }
}
static void order(driver *d, u32 who, sim_cmd c) { c.who = (u8)who; d->cmd[d->n++] = c; }
[[maybe_unused]] static int saw(const sim *s, event_kind k, u32 who, u32 *index) {
    for (int i = 0; i < s->event_count; i++)
        if (s->events[i].kind == k && (who == NOBODY || s->events[i].who == who)) { if (index) *index = s->events[i].index; return 1; }
    return 0;
}
[[maybe_unused]] static const char *told(const sim *s, u32 who) {
    for (int i = s->event_count - 1; i >= 0; i--) if (s->events[i].kind == EV_MESSAGE && s->events[i].to == who) return s->events[i].text;
    return "";
}
[[maybe_unused]] static int refused_as(const sim *s, u32 who, refusal_reason why) {
    for (int i = 0; i < s->refusal_count; i++) if (s->refusals[i].who == who && s->refusals[i].reason == why && s->refusals[i].late == (why >= REFUSE_FIRST_LATE)) return 1;
    return 0;
}

/* One crew of the players named, the first its founder, made the way players make one: found, invite, accept */
[[maybe_unused]] static void crew_up(sim *s, driver *d, const char *name, const u32 *who, int n) {
    sim_cmd found = { .kind = CMD_CREW, .a = CREW_CREATE, .slots = NO_SLOTS };
    snprintf(found.text, sizeof found.text, "%s", name);
    order(d, who[0], found);
    tick(s, d);
    for (int i = 1; i < n; i++) {
        order(d, who[0], (sim_cmd){ .kind = CMD_CREW, .a = CREW_INVITE, .b = person_of(s, who[i]), .slots = NO_SLOTS });
        tick(s, d);
        order(d, who[i], (sim_cmd){ .kind = CMD_CREW, .a = CREW_ACCEPT, .slots = NO_SLOTS });
        tick(s, d);
    }
    for (int i = 0; i < n; i++) {
        const u32 first = person_of(s, who[0]), me = person_of(s, who[i]);
        CHECK(first < MAX_PEOPLE && me < MAX_PEOPLE && s->people[me].crew && s->people[me].crew == s->people[first].crew, "crew %s: player %u is not in it: %s", name, who[i], told(s, who[i]));
    }
}

/* Looks at a point and builds what an honest client would: where its ghost snaps to. Returns the piece or NONE32. */
[[maybe_unused]] static u32 build_looking(sim *s, driver *d, u32 who, const char *id, vec3 at) {
    const vec3 eye = player_eye(s, who), to = v3_sub(at, eye);
    d->in[who].yaw = atan2f(-to.x, -to.z);
    d->in[who].pitch = atan2f(to.y, sqrtf(to.x * to.x + to.z * to.z));
    tick(s, d);                                               /* the head turns */
    placement p;
    build_snap(s, who, piece_of(id), player_eye(s, who), look_dir(s->players[who].yaw, s->players[who].pitch), 0, &p);
    order(d, who, (sim_cmd){ .kind = CMD_BUILD, .a = (u32)piece_of(id), .pos = p.pos, .yaw = p.yaw, .slots = NO_SLOTS });
    tick(s, d);
    u32 index = NONE32;
    if (!saw(s, EV_PIECE_PLACED, who, &index)) printf("  %s not built: %s / %s\n", id, p.why ? p.why : "", told(s, who));
    return index;
}

/* --- things to count --- */
static void count_stack(const item_stack *st, long *n) {
    if (stack_empty(st)) return;
    n[st->item] += st->count;
    for (int k = 0; k < STACK_PARTS; k++) if (st->parts[k].item != NONE16) n[st->parts[k].item] += st->count;
}
/* Every item there is, wherever it lies: with people (also those who are away), in boxes, on the ground, in the air, in work */
[[maybe_unused]] static void count_items(const sim *s, long *n) {
    memset(n, 0, sizeof(long) * MAX_ITEMS);
    for (int w = 0; w < MAX_PLAYERS; w++) {
        const player *p = &s->players[w];
        if (!p->used) continue;
        for (int i = 0; i < BAG_SLOTS; i++) count_stack(&p->bag[i], n);
        for (int i = 0; i < WEAR_COUNT; i++) count_stack(&p->worn[i], n);
        for (int q = 0; q < QUEUE_LEN; q++) if (p->craft[q].count) for (int k = 0; k < 6; k++) count_stack(&p->craft[q].inputs[k], n);
    }
    for (int i = 0; i < MAX_CONTAINERS; i++) if (s->containers[i].used) for (int k = 0; k < CONTAINER_SLOTS; k++) count_stack(&s->containers[i].slot[k], n);
    for (int i = 0; i < MAX_DROPS; i++) if (s->drops[i].used) count_stack(&s->drops[i].stack, n);
    for (int i = 0; i < MAX_PROJECTILES; i++) if (s->projectiles[i].used) count_stack(&s->projectiles[i].thrown, n);
    for (int i = 0; i < MAX_DEVICES; i++) if (s->devices[i].used) for (int q = 0; q < QUEUE_LEN; q++) if (s->devices[i].queue[q].count) for (int k = 0; k < 6; k++) count_stack(&s->devices[i].queue[q].inputs[k], n);
}

/* --- people who press buttons at random --- */
static u32 any_slot(rng *r) { const u32 k = rng_below(r, 10); return k < 6 ? rng_below(r, BAG_SLOTS) : k < 7 ? 100 + rng_below(r, WEAR_COUNT) : 200 + rng_below(r, 20); }

/* What a client that plays by the rules might send, without sense or purpose. Only kinds in d->kinds.
 * It offers what the game's own screen would: nothing that changes what is another's (sim_may, as check.c asks it). */
[[maybe_unused]] static void drive(driver *d, const sim *s) {
    static const u8 often[] = { CMD_MOVE_STACK, CMD_MOVE_STACK, CMD_MOVE_STACK, CMD_MOVE_STACK, CMD_DROP_STACK, CMD_DROP_STACK, CMD_USE_ITEM, CMD_USE_ITEM, CMD_SELECT_HOTBAR, CMD_SELECT_HOTBAR,
        CMD_QUICK_MOVE, CMD_QUICK_MOVE, CMD_QUICK_MOVE, CMD_SORT_BAG, CMD_CRAFT, CMD_CRAFT, CMD_CRAFT, CMD_CRAFT_CANCEL, CMD_ATTACH_PART, CMD_DETACH_PART, CMD_REPAIR, CMD_DISMANTLE, CMD_RESEARCH,
        CMD_BUILD, CMD_BUILD, CMD_BUILD, CMD_BUILD, CMD_UPGRADE_PIECE, CMD_REPAIR_PIECE, CMD_REMOVE_PIECE, CMD_USE_PIECE, CMD_USE_PIECE, CMD_USE_PIECE, CMD_CLOSE, CMD_TOGGLE_DEVICE, CMD_LINK,
        CMD_UNLINK, CMD_SET_FILTER, CMD_INTERACT, CMD_INTERACT, CMD_INTERACT, CMD_INTERACT, CMD_INTERACT, CMD_RELOAD };
    static const char *const builds[] = { "foundation_wood", "foundation_wood", "wall_wood", "floor_wood", "doorway_wood", "door_wood", "chest_wood", "workbench", "campfire", "bed_roll" };
    rng *const r = &d->r;
    /* Not piece_top and device_top: after loading those are as low as they can be, in a running game they are not */
    u32 pieces = (u32)s->piece_top, devices = (u32)s->device_top;
    while (pieces > 1 && !s->pieces[pieces - 1].used) pieces--;
    while (devices > 1 && !s->devices[devices - 1].used) devices--;
    pieces = pieces ? pieces : 1; devices = devices ? devices : 1;
    for (u32 w = 0; w < (u32)s->player_top; w++) {
        if (!player_active(s, w)) continue;
        const player *const p = &s->players[w];
        sim_input *const in = &d->in[w];
        if (rng_below(r, 30) == 0)
            *in = (sim_input){ (float)((int)rng_below(r, 3) - 1), rng_below(r, 4) ? -1.0f : 1.0f, remainderf(p->yaw + rng_range(r, -0.8f, 0.8f), 2 * PI_F), rng_range(r, -0.9f, 0.4f),
                               rng_below(r, 8) == 0, rng_below(r, 3) == 0, rng_below(r, 12) == 0, rng_below(r, 3) == 0, rng_below(r, 8) == 0 };
        if (rng_below(r, d->every ? d->every : 5) || d->n >= (int)COUNT(d->cmd)) continue;
        sim_cmd c = { .kind = often[rng_below(r, COUNT(often))], .slots = NO_SLOTS };
        if (rng_below(r, 400) == 0) c.kind = CMD_SLEEP;
        if (s->rules.online) {                   /* buttons a game alone does not have; it draws no number for them either */
            const u32 k = rng_below(r, 900);
            if (k < 60) c.kind = k < 20 ? CMD_LOCK : CMD_CREW; else if (k == 60) c.kind = CMD_UNSTUCK; else if (k < 80) c.kind = CMD_EMOTE;
        }
        if (p->life.dead) c.kind = CMD_RESPAWN;
        if (!(d->kinds & KIND(c.kind))) continue;
        const u32 aimed = p->target.kind == BODY_PIECE && rng_below(r, 4) ? p->target.index : rng_below(r, pieces);
        const u32 dev = aimed < MAX_PIECES && s->pieces[aimed].used && s->pieces[aimed].device != NONE16 && rng_below(r, 4) ? s->pieces[aimed].device : rng_below(r, devices);
        switch (c.kind) {
        case CMD_MOVE_STACK: c.a = any_slot(r); c.b = any_slot(r); c.n = rng_below(r, 3) ? 0 : 1 + rng_below(r, 5); break;
        case CMD_DROP_STACK: c.a = rng_below(r, BAG_SLOTS); c.n = rng_below(r, 3); break;
        case CMD_USE_ITEM: case CMD_REPAIR: case CMD_DISMANTLE: c.a = rng_below(r, BAG_SLOTS); break;
        case CMD_QUICK_MOVE: c.a = any_slot(r); break;
        case CMD_SELECT_HOTBAR: c.a = rng_below(r, HOTBAR); break;
        case CMD_CRAFT: {
            c.a = rng_below(r, (u32)C.recipe_count); c.n = 1 + rng_below(r, 3);
            c.b = p->open_device != NONE32 && s->devices[p->open_device].kind == DEVICE_STATION ? p->open_device : NONE32;
            const char *why;                     /* mostly something that can be made, as from the list on the screen */
            for (u32 k = 0; k < (u32)C.recipe_count && rng_below(r, 4) && !recipe_can(s, w, (int)c.a, c.b, 0, &why); k++) c.a = (c.a + 1) % (u32)C.recipe_count;
            break;
        }
        case CMD_CRAFT_CANCEL: c.a = rng_below(r, QUEUE_LEN); c.b = rng_below(r, 2) ? NONE32 : p->open_device; break;
        case CMD_ATTACH_PART: c.a = rng_below(r, BAG_SLOTS); c.b = rng_below(r, BAG_SLOTS); break;
        case CMD_DETACH_PART: c.a = rng_below(r, BAG_SLOTS); c.b = rng_below(r, STACK_PARTS); break;
        case CMD_RESEARCH: c.a = rng_below(r, (u32)C.research_count); break;
        case CMD_BUILD: {
            const int def = piece_of(builds[rng_below(r, COUNT(builds))]);
            placement at;
            build_snap(s, w, def, player_eye(s, w), look_dir(p->yaw, p->pitch), (float)rng_below(r, 4) * PI_F * 0.5f, &at);
            c.a = (u32)def; c.pos = at.pos; c.yaw = at.yaw;
            break;
        }
        case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: case CMD_USE_PIECE: c.a = aimed; break;
        case CMD_TOGGLE_DEVICE: case CMD_UNLINK: c.a = dev; break;
        case CMD_SET_FILTER: c.a = dev; c.b = rng_below(r, 2) ? NONE16 : rng_below(r, (u32)C.item_count); break;
        case CMD_LINK: c.a = dev; c.b = rng_below(r, devices); c.n = rng_below(r, 3); break;
        case CMD_EMOTE: c.a = rng_below(r, EMOTE_COUNT); break;
        case CMD_LOCK: c.a = aimed; c.b = rng_below(r, LOCK_KINDS); break;
        case CMD_CREW: {                         /* mostly founding, asking and saying yes; now and then somebody goes */
            static const u8 acts[] = { CREW_CREATE, CREW_INVITE, CREW_INVITE, CREW_INVITE, CREW_ACCEPT, CREW_ACCEPT, CREW_ACCEPT, CREW_ACCEPT, CREW_DECLINE, CREW_LEAVE, CREW_REMOVE, CREW_HAND_OVER };
            c.a = rng_below(r, 40) ? acts[rng_below(r, COUNT(acts))] : CREW_LEAVE;
            if (c.a >= CREW_LEAVE && rng_below(r, 6)) c.a = CREW_ACCEPT;
            c.b = person_of(s, rng_below(r, (u32)s->player_top));
            if (c.b >= MAX_PEOPLE) c.b = p->person;
            snprintf(c.text, sizeof c.text, "Crew of %u", w);
            break;
        }
        default: break;
        }
        /* The screen offers no such thing for what is another's */
        const u32 thing = c.kind == CMD_UPGRADE_PIECE || c.kind == CMD_REMOVE_PIECE || c.kind == CMD_LOCK ? c.a : c.kind == CMD_UNLINK || c.kind == CMD_SET_FILTER || c.kind == CMD_LINK ? s->devices[c.a].piece : NONE32;
        if (thing < (u32)s->piece_top && s->pieces[thing].used && !sim_may(s, w, thing, c.kind == CMD_LOCK ? RIGHT_LOCK : RIGHT_CHANGE)) continue;
        if (c.kind == CMD_LINK && s->devices[c.b].used && s->devices[c.b].piece < (u32)s->piece_top && !sim_may(s, w, s->devices[c.b].piece, RIGHT_CHANGE)) continue;
        order(d, w, c);
    }
}

/* Something in every pocket, so that the buttons do something */
[[maybe_unused]] static void kit(sim *s, u32 who, u64 seed) {
    static const char *const basics[] = { "log", "plank", "stone", "stick", "fiber" };
    rng r = rng_seed(seed * 977 + who);
    player *const p = &s->players[who];
    if (who % 2 == 0) memset(p->known, 1, (size_t)C.research_count);     /* half of them have learnt it all */
    p->insight = 40;
    for (size_t i = 0; i < COUNT(basics); i++) player_give(s, who, stack_make(&C, item_of(basics[i]), 30, 50));
    for (int i = 0; i < 8; i++) {
        const int item = (int)rng_below(&r, (u32)C.item_count);
        player_give(s, who, stack_make(&C, item, 1 + (int)rng_below(&r, (u32)mini(C.items[item].stack_max, 10)), 20 + (int)rng_below(&r, 80)));
    }
}

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec * 1e-6; }
