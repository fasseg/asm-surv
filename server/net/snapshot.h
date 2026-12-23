/* State for one client, 20 times a second, in one packet that fits the path.
 * For everything a client is told about, the server remembers per group of fields what it last sent and in which
 * packet. A group goes out again when it changed, or when the channel reports its packet lost and nothing newer
 * went out since; so the client's baseline is always "the last one that was not lost", and what is sent is only what
 * differs from it. Values are absolute and quantised: a lost packet never breaks a later one.
 * A creature's health is a group like the others here (AG_VITAL), told only to those the caller names, and never while
 * the creature is whole: that is what a client assumes of whatever it meets.
 * When more changed than fits, those waiting longest and standing nearest go first. */
#pragma once
#include "net/proto.h"
#include "net/interest.h"

enum { SNAP_RING = 64, SNAP_ENTRIES = 192, SNAP_GROUP_BYTES = 16 };

typedef struct replica { u32 hash[AG_COUNT]; u16 seq[AG_COUNT]; u16 prio; u8 known, again; } replica;   /* again: groups, or SNAP_GONE, that got lost */
typedef struct snap_entry { u16 id; u8 groups; } snap_entry;
typedef struct snap_packet { u16 seq, count; u8 used; snap_entry e[SNAP_ENTRIES]; } snap_packet;
typedef struct snap_client {
    replica players[MAX_PLAYERS], creatures[MAX_CREATURES], meta[2];
    snap_packet ring[SNAP_RING];
    u16 seq;
    u32 world_tick;                 /* when the world block last went out */
    u64 sent_entries, sent_bytes, packets;
} snap_client;

/* One entity, encoded once per tick for everybody who gets it */
typedef struct snap_wire { u8 bytes[AG_COUNT][SNAP_GROUP_BYTES]; u8 bits[AG_COUNT]; u32 hash[AG_COUNT]; vec3 pos; u8 used; } snap_wire;
typedef struct snap_cache { snap_wire players[MAX_PLAYERS], creatures[MAX_CREATURES]; } snap_cache;

void snap_wire_make(snap_wire *w, const net_actor *a, int kind);
void snap_actor_of_player(const sim *s, u32 who, net_actor *out);       /* flags AIM, SHOOT and the blow counter are the caller's */
void snap_actor_of_creature(const sim *s, u32 index, net_actor *out);

typedef struct snap_job {
    const sim *s; const snap_cache *cache; const interest *see;
    u32 who, tick, ack;             /* ack: the last input of this client that was carried out */
    const snap_wire *decoy; u32 decoy_index;   /* a creature only this client is told about, or 0 */
    const u8 *vital;                /* a bit per creature: this client is told its health. 0: of none */
    int budget;                     /* bytes */
    u32 creatures;                  /* creature slots to look at: past every one this client may know and the decoy */
} snap_job;
/* Writes one PM_SNAPSHOT message. Returns its length; *tag is what to hand to the channel with it. */
int snap_build(snap_client *sc, const snap_job *j, u8 *out, int cap, u32 *tag);
void snap_verdict(snap_client *sc, u32 tag, int delivered);
