/* What only its owner is told: bag, what is worn, the craft queue, research, skills, and what is in the container or
 * the device that is open right now. Compared with what was told last and sent as the difference, on a reliable
 * stream, so the differences add up. Nothing of this ever goes to anybody else. */
#pragma once
#include "net/proto.h"

typedef struct own_seen {
    u8 any, box_open, panel_open;
    u32 craft_tick, panel_tick;
    item_stack slot[OWN_SLOTS];
    own_craft craft;
    own_know know;
    u16 skill[SKILL_COUNT];
    own_misc misc;
    own_box box;
    own_panel panel;
    own_person person;
    own_show show;
    own_left left; u32 left_version;
    own_raid raid;
    own_pipes pipes; u32 pipes_tick;
} own_seen;

/* Whose remains lie where and still hold something, and which bases are raided. Kept up from the simulation's stamps
 * and looked up once for everybody, so that nobody has to go through every container and base for every player: call
 * own_graves_tick after every sim_tick. */
typedef struct own_graves own_graves;
own_graves *own_graves_create(void);
void own_graves_destroy(own_graves *g);
void own_graves_tick(own_graves *g, const sim *s);

/* Writes a PM_OWN message with what is new in the chests `who` draws on, compared with `seen`, which is what the client's
 * sim.stock_told is by now; `next` is what it becomes once this is on its way. Returns its length, 0 when there is nothing
 * new. *more: not all of it fitted, ask again soon. */
u32 own_stock_make(const sim *s, u32 who, const stock_told *seen, stock_told *next, u8 *buf, u32 cap, int *more);

/* Writes a PM_OWN message with what is new for `who`. Returns its length, 0 when there is nothing. `next` is what
 * `seen` has to become once the message is on its way: own_seen is only changed by the caller. graves: 0 tells no places. */
u32 own_make(const sim *s, u32 who, const own_graves *graves, const own_seen *seen, own_seen *next, u8 *buf, u32 cap);
