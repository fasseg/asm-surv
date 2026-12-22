/* What stands and lies in the world, told by the square of the map it is in: pieces, devices from outside, links,
 * containers from outside, drops, and the nodes that are not as the seed made them. The simulation's stamps say what
 * changed (sim/stamps.c); here each square keeps its things in a list, newest change first, so that telling a client
 * what is new costs as much as there is news. Per client there is one number per square and kind: up to which change
 * it has been told. No memory per thing and client. */
#pragma once
#include "net/proto.h"

typedef struct things things;
typedef struct things_seen {
    u32 told[TK_COUNT][THING_CELLS];        /* the stamp (tick + 1) up to which this client knows the square. 0: nothing */
    struct { u8 active, kind, first; u16 cell; u32 next, told; } full;   /* a whole square on its way, slot by slot */
    /* whose things it was shown: folk.c tells it their names. fresh: since it was last told */
    u8 owners[MAX_PEOPLE / 8], owners_fresh[MAX_PEOPLE / 8]; int owners_any;
} things_seen;
typedef int (*things_send)(void *ctx, const u8 *data, u32 len);          /* 0: taken */

things *things_create(sim *s);              /* turns the stamps on */
void things_destroy(things *t);
void things_tick(things *t, const sim *s);  /* after every sim_tick */
/* Hands PM_THINGS messages for a client at `pos` to `send`, about `budget` bytes of them. Returns the bytes handed
 * over; *more is set while a whole square is still on its way or others wait. */
int things_tell(things *t, const sim *s, things_seen *seen, vec3 pos, int budget, things_send send, void *ctx, int *more);
float things_reach(int kind);               /* metres */
