/* stamps.c: every change that shows gets the tick it happened in, whoever made it, and what does not show gets none. */
#include "base_fixture.h"

#define G 10.0f
#define Y 10.1f                    /* top of a foundation on the flat ground */

static void step(sim *s) { tick(s); stamps_tick(s); }
static void steps(sim *s, int n) { for (int i = 0; i < n; i++) step(s); }

static void test_pieces(void) {
    sim *s = make_sim(flat);
    const int f = put(s, "foundation_wood", v3(0, Y, 0), 0), wall = put(s, "wall_wood", v3(0, Y, -1.5f), 0);
    if (f < 0 || wall < 0) { CHECK(0, "nothing built: %s", last_message(s)); free_sim(s); return; }
    steps(s, 30);
    const sim_stamps *st = sim_stamps_on(s);
    CHECK(st == s->stamps && st->piece[f] == s->tick && st->piece[wall] == s->tick && st->piece[500] == s->tick, "turned on: everything is news");
    const u64 on = s->tick;
    steps(s, 120);
    CHECK(st->piece[f] == on && st->piece[wall] == on && st->newest[STAMP_PIECE] == on && !st->changed[STAMP_PIECE], "what stands gets no stamp (%llu)", (unsigned long long)st->newest[STAMP_PIECE]);

    /* Built: the stamp of the tick it was built in */
    const int more = put(s, "wall_wood", v3(1.5f, Y, 0), PI_F * 0.5f);
    if (more < 0) { CHECK(0, "no second wall: %s", last_message(s)); free_sim(s); return; }
    step(s);
    CHECK(st->piece[more] == s->tick && st->newest[STAMP_PIECE] == s->tick && st->changed[STAMP_PIECE] >= 1, "%llu", (unsigned long long)st->piece[more]);
    CHECK(st->piece[f] == on, "and only it and what it changed");
    steps(s, 60);
    const u64 quiet = s->tick;

    /* Changed by hand, as nobody in the game does: no call says so, the stamp is there all the same */
    s->pieces[wall].hp -= 3;
    step(s);
    CHECK(st->piece[wall] == s->tick && st->piece[more] < quiet, "hit");
    s->pieces[wall].open = 1;
    step(s);
    CHECK(st->piece[wall] == s->tick, "opened");
    const u64 opened = s->tick;
    s->pieces[wall].body ^= 0;                               /* what does not show: nothing */
    steps(s, 5);
    CHECK(st->piece[wall] == opened);

    /* Gone, the highest slot too: the empty slot has the stamp of the tick it was emptied in */
    const int top = s->piece_top;
    piece_destroy(s, (u32)more, NOBODY);
    step(s);
    CHECK(!s->pieces[more].used && st->piece[more] == s->tick, "removed");
    CHECK(more != top - 1 || s->piece_top < top, "the top came down");
    const u64 gone = s->tick;
    steps(s, 10);
    CHECK(st->piece[more] == gone, "and stays there");

    /* After loading nothing is what it was */
    stamps_all(s);
    CHECK(st->piece[f] == s->tick && st->piece[more] == s->tick && st->newest[STAMP_PIECE] == s->tick);
    free_sim(s);
}

static void test_devices(void) {
    sim *s = make_sim(flat);
    const int sun = put(s, "solar", v3(0, G, 0), 0), cell = put(s, "battery", v3(3, G, 0), 0), lamp = put(s, "lamp", v3(6, G, 0), 0), sw = put(s, "switch", v3(4.5f, G, 0), 0);
    CHECK(sun >= 0 && cell >= 0 && lamp >= 0 && sw >= 0);
    wire(s, sun, cell, LINK_POWER); wire(s, cell, sw, LINK_POWER);
    steps(s, 60);
    const sim_stamps *st = sim_stamps_on(s);
    const u64 on = s->tick;
    steps(s, 120);
    CHECK(st->device[id_of(s, lamp)] == on && st->device[id_of(s, cell)] == on, "a battery that fills shows nothing of it");
    CHECK(st->newest[STAMP_LINK] == on);

    /* A cable: a link, and the lamp that lights up */
    wire(s, sw, lamp, LINK_POWER);
    step(s);
    CHECK(st->newest[STAMP_LINK] == s->tick && st->changed[STAMP_LINK] == 1, "the new link");
    steps(s, 30);
    CHECK(dev(s, lamp)->satisfied == 1 && st->device[id_of(s, lamp)] > on, "lit");
    const u64 lit = st->device[id_of(s, lamp)];
    steps(s, 120);
    CHECK(st->device[id_of(s, lamp)] == lit, "and burning on");

    /* Switched off */
    network_command(s, 0, &(sim_cmd){ .kind = CMD_TOGGLE_DEVICE, .a = id_of(s, sw) });
    steps(s, 12);
    CHECK(st->device[id_of(s, sw)] > lit && st->device[id_of(s, lamp)] > lit && dev(s, lamp)->satisfied == 0, "dark");

    /* What only its panel shows */
    const u64 before = st->device[id_of(s, cell)];
    dev(s, cell)->progress += 1; dev(s, cell)->timer += 1;
    steps(s, 3);
    CHECK(st->device[id_of(s, cell)] == before);
    /* A turret that turns */
    dev(s, cell)->aim_yaw += 0.5f;
    step(s);
    CHECK(st->device[id_of(s, cell)] == s->tick);
    free_sim(s);
}

static void test_containers(void) {
    sim *s = make_sim(flat);
    const int chest = put(s, "chest", v3(0, G, 0), 0);
    CHECK(chest >= 0);
    const u32 bin = dev(s, chest)->container;
    container *c = &s->containers[bin];
    steps(s, 10);
    const sim_stamps *st = sim_stamps_on(s);
    const u64 on = s->tick;

    /* Closed: what goes in is nobody's news */
    item_stack wood = stack_make(&C, I_WOOD, 20, 50);
    slots_add(&C, c->slot, c->slots, &wood);
    steps(s, 5);
    CHECK(st->container[bin] == on, "filled while closed");

    /* Opened: now it is, once */
    s->players[0].open_container = bin;
    step(s);
    CHECK(st->container[bin] == s->tick, "opened");
    const u64 opened = s->tick;
    steps(s, 20);
    CHECK(st->container[bin] == opened, "nothing moves in it");
    c->slot[0].count--;
    step(s);
    CHECK(st->container[bin] == s->tick, "one taken out while open");

    /* Seen through its device's panel the same */
    s->players[0].open_container = NONE32;
    steps(s, 3);
    const u64 closed = st->container[bin];
    c->slot[0].count--;
    steps(s, 3);
    CHECK(st->container[bin] == closed);
    s->players[0].open_device = id_of(s, chest);
    step(s);
    CHECK(st->container[bin] == s->tick, "open as a device");
    s->players[0].open_device = NONE32;

    /* Its outside always */
    steps(s, 3);
    c->looted = 1;
    step(s);
    CHECK(st->container[bin] == s->tick, "looted");
    free_sim(s);
}

static void test_loose_things(void) {
    sim *s = make_sim(flat);
    s->layout->node_count = 8;
    for (int i = 0; i < 8; i++) s->nodes[i] = (node_state){ .hp = 10, .body = PHYS_NONE };
    steps(s, 5);
    const sim_stamps *st = sim_stamps_on(s);
    const u64 on = s->tick;

    /* Drops: there, moved, less, gone */
    drop_spawn(s, stack_make(&C, I_WOOD, 5, 50), v3(2, G + 1, 2), v3(0, 0, 0));
    CHECK(s->drops[0].used);
    step(s);
    CHECK(st->drop[0] == s->tick && st->changed[STAMP_DROP] == 1, "dropped");
    const u64 dropped = s->tick;
    s->drops[0].age += 3; s->drops[0].vel.y -= 1;            /* neither shows */
    steps(s, 4);
    CHECK(st->drop[0] == dropped);
    s->drops[0].pos.y -= 0.2f;
    step(s);
    CHECK(st->drop[0] == s->tick, "fell");
    s->drops[0].stack.count = 4;
    step(s);
    CHECK(st->drop[0] == s->tick, "one picked");
    s->drops[0] = (drop){ .stack = EMPTY_STACK };
    step(s);
    CHECK(st->drop[0] == s->tick, "gone");

    /* Nodes: struck and felled, not the time until they grow again */
    s->nodes[3].hp = 6;
    step(s);
    CHECK(st->node[3] == s->tick && st->node[2] == on && st->changed[STAMP_NODE] == 1, "struck");
    s->nodes[3].gone = 1; s->nodes[3].respawn = 600;
    step(s);
    CHECK(st->node[3] == s->tick, "felled");
    const u64 felled = s->tick;
    for (int i = 0; i < 30; i++) { s->nodes[3].respawn -= SIM_DT; step(s); }
    CHECK(st->node[3] == felled, "waiting to grow shows nothing");

    /* Creatures: where they are and what they do, not what they plan */
    s->creatures[5] = (creature){ .used = 1, .mode = CM_WANDER, .hp = 40, .target = NOBODY, .body.pos = v3(4, G, 4) };
    s->creature_top = 6;
    step(s);
    CHECK(st->creature[5] == s->tick && st->creature[4] == on, "appeared");
    const u64 appeared = s->tick;
    s->creatures[5].timer += 1; s->creatures[5].goal = v3(9, G, 9); s->creatures[5].anim_time += 0.3f; s->creatures[5].body.vel.x = 1;
    steps(s, 3);
    CHECK(st->creature[5] == appeared, "thinking");
    s->creatures[5].body.pos.x += 0.05f;
    step(s);
    CHECK(st->creature[5] == s->tick, "a step");
    s->creatures[5].hp -= 5;
    step(s);
    CHECK(st->creature[5] == s->tick, "hurt");
    s->creatures[5].mode = CM_DEAD;
    step(s);
    CHECK(st->creature[5] == s->tick, "dead");
    s->creatures[5].used = 0; s->creature_top = 0;
    step(s);
    CHECK(st->creature[5] == s->tick, "and gone, with the top below it");
    const u64 last = s->tick;
    steps(s, 5);
    CHECK(st->creature[5] == last && st->newest[STAMP_CREATURE] == last);
    free_sim(s);
}

/* The whole game with the stamps on is the same game: they only look */
static void test_cost(void) {
    sim *s = make_sim(flat);
    for (int z = 0; z < 40; z++) for (int x = 0; x < 40; x++) put(s, "foundation_wood", v3(3 * (float)x, Y, 3 * (float)z), 0);
    for (int i = 0; i < 200; i++) put(s, i % 2 ? "lamp" : "chest", v3(3 * (float)(i % 40), Y, 3 * (float)(i / 40)), 0);
    sim_stamps_on(s);
    steps(s, 30);
    const double t0 = now_ms();
    for (int i = 0; i < 200; i++) stamps_tick(s);
    printf("stamps: %d pieces, %d devices: %.3f ms a tick (sanitizers on)\n", s->piece_top, s->device_top, (now_ms() - t0) / 200);
    CHECK(!s->stamps->changed[STAMP_PIECE] && !s->stamps->changed[STAMP_DEVICE] && !s->stamps->changed[STAMP_CONTAINER]);
    free_sim(s);
}

int main(void) {
    make_content();
    test_pieces();
    test_devices();
    test_containers();
    test_loose_things();
    test_cost();
    printf("stamps: %d failures\n", failures);
    return failures != 0;
}
