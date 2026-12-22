/* What server and client say to each other once the transport stands. Every message has one function that both
 * writes and reads it (bits.h), so the two sides can't drift apart. Layout and reasoning: docs/net_protocol.md, part 2.
 * Nothing here knows of sockets; it needs the simulation's types only. */
#pragma once
#include "net/bits.h"
#include "sim/sim.h"

enum {
    PROTO_VERSION = 1,
    PROTO_PORT = 24642,             /* UDP, unless the server's owner says otherwise */
    PROTO_NAME = 24,
    PROTO_REPEAT = 6,               /* inputs per packet: the new one and the five before it, so each travels three times */
    PROTO_SNAP_TICKS = 3,           /* a snapshot every third tick: 20 a second */
    PROTO_INPUT_TICKS = 2,          /* inputs leave every second tick: 30 packets a second */
    PROTO_EVENTS = 48,              /* per message */
    PROTO_PIECES = 40,
};
/* Reliable streams (channel.h has four). Unreliable: PM_INPUT up, PM_SNAPSHOT down. */
enum { PS_CONTROL, PS_STATE, PS_EVENTS, PS_BULK };
typedef enum proto_msg {
    PM_NONE,
    PM_HELLO,        /* up, control: version, content, name */
    PM_WELCOME,      /* down, control: the seed to make the world from */
    PM_READY,        /* up, control: the world is made, here is what came out */
    PM_ENTER,        /* down, control: you are in, as this player */
    PM_INPUT,        /* up, unreliable */
    PM_SNAPSHOT,     /* down, unreliable, tagged */
    PM_COMMAND,      /* up, state */
    PM_EVENTS,       /* down, events */
    PM_PIECES,       /* down, state */
    PM_ROSTER,       /* down, control: who is here */
    PM_CHAT,         /* both ways. Kept free for N7 */
    PM_OWN,          /* down, state: bag and the like. Kept free for N5 */
    PM_COUNT
} proto_msg;

typedef struct proto_hello { u32 version; u64 content; char name[PROTO_NAME]; } proto_hello;
typedef struct proto_welcome { u64 seed; u32 version; sim_rules rules; } proto_welcome;
typedef struct proto_ready { u64 terrain, layout; } proto_ready;
typedef struct proto_enter { u32 slot, tick; double time; } proto_enter;
typedef struct proto_roster { u32 slot; u8 here; char name[PROTO_NAME]; } proto_roster;

/* in[0] belongs to tick `seq` of the client's own count, in[1] to the one before. view: the server tick the picture
 * showed when in[0] was sampled, so that the server can look at its world as the player saw it. */
typedef struct proto_input { u32 seq, count, view; sim_input in[PROTO_REPEAT]; } proto_input;

/* The receiver's own body, exact: it is what the client replays its unconfirmed inputs on. */
typedef struct proto_self {
    vec3 pos, vel, ground_normal;
    float stamina, fall_speed, swing, reload, draw;
    u8 grounded, crouching, sprinting, in_water, dead, sleeping, hotbar;
} proto_self;
/* ... and what its owner alone gets to know of it, to a tenth */
typedef struct proto_body {
    survival life;
    float carry_weight, carry_max;
    u16 worn[WEAR_COUNT], held;
    vec3 spawn;
} proto_body;
typedef struct proto_world { double time; weather weather; u8 climate_stage; } proto_world;   /* weather: what shows, not what comes next */

/* A player or a creature as others see it. Never health, bag or anything else that is the owner's business. */
enum { ACT_GROUNDED = 1, ACT_CROUCH = 2, ACT_DEAD = 4, ACT_AIM = 8, ACT_SWING = 16, ACT_SPRINT = 32, ACT_WATER = 64, ACT_SHOOT = 128 };
enum { AG_MOVE = 1, AG_LOOK = 2, AG_GEAR = 4, AG_ACT = 8, AG_ALL = 15, AG_COUNT = 4 };
typedef struct net_actor {
    vec3 pos, vel;
    float yaw, pitch;
    u16 def;                        /* creature: its kind. Player: what the hand holds, NONE16 for nothing */
    u16 worn[WEAR_COUNT];           /* players */
    u8 flags;
    u8 anim;                        /* creature: clip. Player: counts up with every blow taken */
    u8 draw, empty;                 /* players: how far the bow is drawn or the arm is back, 0..15; nothing loaded in the held thing */
} net_actor;
/* What a snapshot names: kind in the top bits, index below */
enum { NK_PLAYER, NK_CREATURE, NK_META, NK_KINDS, NK_SHIFT = 12, NK_INDEX = (1 << NK_SHIFT) - 1, META_BODY = 0, META_WORLD = 1 };
enum { SNAP_GONE = 0x80 };          /* in the place of the groups: it left the receiver's world */

typedef struct net_piece { u32 index; u8 used, open, on, owner; u16 def; vec3 pos; float yaw, hp, stability; } net_piece;

/* Each returns nothing; b->bad says whether the data was sound. Reading never trusts a number: every index is
 * checked against `c` where one is given. */
void proto_hello_x(bitio *b, proto_hello *m);
void proto_welcome_x(bitio *b, proto_welcome *m);
void proto_ready_x(bitio *b, proto_ready *m);
void proto_enter_x(bitio *b, proto_enter *m);
void proto_roster_x(bitio *b, proto_roster *m);
void proto_input_x(bitio *b, proto_input *m);
void proto_self_x(bitio *b, proto_self *m);
void proto_body_x(bitio *b, proto_body *m, const content *c);
void proto_world_x(bitio *b, proto_world *m);
void proto_actor_x(bitio *b, net_actor *a, int kind, u32 groups, const content *c);
void proto_piece_x(bitio *b, net_piece *p, const content *c);
void proto_cmd_x(bitio *b, sim_cmd *m);
void proto_event_x(bitio *b, sim_event *e);

/* The values the other side will see, so that both sides compute with the same numbers */
void proto_input_snap(sim_input *in);
u64 proto_content_hash(const content *c);
u64 proto_terrain_hash(const terrain *t);
u64 proto_layout_hash(const world_layout *w);
void proto_app_hash(const content *c, u8 out[32]);      /* for the handshake: protocol version and content */
