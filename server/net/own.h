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
} own_seen;

/* Writes a PM_OWN message with what is new for `who`. Returns its length, 0 when there is nothing. `next` is what
 * `seen` has to become once the message is on its way: own_seen is only changed by the caller. */
u32 own_make(const sim *s, u32 who, const own_seen *seen, own_seen *next, u8 *buf, u32 cap);
