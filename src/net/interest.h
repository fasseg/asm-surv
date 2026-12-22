/* Who is told about whom. Players and creatures are sent while they are near and have not been behind solid cover
 * for a while; what a client was never told, no cheat on it can show. Pieces go by distance alone (server.c).
 * Cheap for a crowd: whoever is close is sent without a single ray, and the rays for the rest are rationed. */
#pragma once
#include "sim/sim.h"

#define INTEREST_RANGE 250.0f       /* players and creatures. They are dropped 20 m further out, so that nobody flickers at the edge */
#define INTEREST_NEAR 40.0f         /* this close cover is not asked about: sound and a step sideways give them away anyway */
#define INTEREST_PIECES 700.0f
enum { INTEREST_HIDE_TICKS = 2 * SIM_HZ };   /* out of sight for this long: left out */

typedef struct interest {
    u32 last_player[MAX_PLAYERS], last_creature[MAX_CREATURES];   /* tick + 1 at which a free line was last found, 0 = never */
    u8 see_player[MAX_PLAYERS], see_creature[MAX_CREATURES];      /* the answer */
    u32 cursor, cursor_seen;
    u64 rays;                                                     /* cast so far, for the statistics */
} interest;

/* For player `who`, at most `targets` hidden candidates are looked at with rays; the others keep their answer until their turn. */
void interest_update(interest *it, const sim *s, u32 who, u32 tick, int targets, u32 creatures);   /* creatures: slots to look at; never fewer than before */
/* One free line from eye to a body at `feet` of that height? */
int interest_sight(const sim *s, vec3 eye, vec3 feet, float height);
