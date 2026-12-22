/* Who is who, for the clients: people (name, crew, and their slot while they are in the world), crews, and whose base
 * is whose. With the owner, lock and base of every piece (things.c) that is what sim_may and claim_problem ask, so a
 * client offers what the server will allow. Crews and bases go to everybody: they say nothing of where anything is.
 * People go to who has a use for the name: everybody in the world, the own crew, the owners of what one was shown.
 * Invitations, records of who is away and what they left where never leave the server (own.c tells one's own). */
#pragma once
#include "net/proto.h"

typedef struct folk folk;
typedef struct folk_seen {
    u32 told[FK_COUNT];                     /* the stamp up to which this client knows each kind */
    u16 crew;                               /* its own, when last looked: joining one makes its people known */
    u8 known[MAX_PEOPLE / 8];               /* told once: told again when anything of it changes */
} folk_seen;
typedef int (*folk_send)(void *ctx, const u8 *data, u32 len);

folk *folk_create(void);
void folk_destroy(folk *f);
void folk_tick(folk *f, const sim *s);      /* every tick; it looks for changes a few times a second */
/* PM_FOLK messages for the player in `slot`. want: people whose name it has a use for (bits); fresh: those of them it
 * has to be told whatever it was told before, cleared here. Returns the bytes handed over. */
int folk_tell(folk *f, const sim *s, folk_seen *seen, u32 slot, const u8 *want, u8 *fresh, int *any_fresh, folk_send send, void *ctx);
