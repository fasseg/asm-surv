/* What server and client say to each other once the transport stands. Every message has one function that both
 * writes and reads it (bits.h), so the two sides can't drift apart. Layout and reasoning: docs/net_protocol.md, part 2.
 * Nothing here knows of sockets; it needs the simulation's types only. */
#pragma once
#include "net/bits.h"
#include "sim/sim.h"

enum {
    PROTO_VERSION = 7,
    PROTO_PORT = 24642,             /* UDP, unless the server's owner says otherwise */
    PROTO_NAME = 24,
    PROTO_CHAT = 200,               /* bytes of one line, with its end */
    PROTO_TITLE = 48,               /* the server's name */
    PROTO_NOTE = 160,               /* what the server tells whoever comes in */
    PROTO_REPEAT = 6,               /* inputs per packet: the new one and the five before it, so each travels three times */
    PROTO_SNAP_TICKS = 3,           /* a snapshot every third tick: 20 a second */
    PROTO_INPUT_TICKS = 2,          /* inputs leave every second tick: 30 packets a second */
    PROTO_EVENTS = 48,              /* per message */
    PROTO_SHOTS = 48,               /* projectiles per message: the nearest. They fit one packet */
    PROTO_SHOT_RANGE = 200,         /* metres */
    PROTO_THINGS_BYTES = 30000,     /* one PM_THINGS message at most: a large cell comes in several */
};
/* Reliable streams (channel.h has four). Unreliable: PM_INPUT up, PM_SNAPSHOT down. */
enum { PS_CONTROL, PS_STATE, PS_EVENTS, PS_BULK };
typedef enum proto_msg {
    PM_NONE,
    PM_HELLO,        /* up, control: version, content, name */
    PM_WELCOME,      /* down, control: the seed and the map to make the world from */
    PM_READY,        /* up, control: the world is made, here is what came out */
    PM_ENTER,        /* down, control: you are in, as this player */
    PM_INPUT,        /* up, unreliable */
    PM_SNAPSHOT,     /* down, unreliable, tagged */
    PM_COMMAND,      /* up, state */
    PM_EVENTS,       /* down, events */
    PM_ROSTER,       /* down, control: who is here */
    PM_CHAT,         /* both ways, control: a line to everybody or to the crew; down also the server's own notices */
    PM_OWN,          /* down, state: bag and the like */
    PM_INFO,         /* down, control: the server's name, rules and places, and the receiver's role. Again when they change */
    PM_PINGS,        /* down, control: everybody's round trip, every few seconds */
    PM_ADMIN,        /* up, control: a console line for the server. Taken from admins only; the answer comes as CHAT_SERVER */
    PM_THINGS,       /* down, bulk: what stands and lies in one square of the map: pieces, devices, links, containers, drops, nodes */
    PM_SETTLED,      /* down, bulk: nothing more: all that is near you has been told. After joining, and after every larger load */
    PM_SHOTS,        /* down, unreliable: what flies near you right now, with every snapshot while there is anything */
    PM_FOLK,         /* down, state: who is who: people, crews, and whose base is whose */
    PM_HUSH,         /* down, control: your last line was not passed on, wait so long */
    PM_MATES,        /* down, unreliable: where the people of your crew are, once a second */
    PM_BANS,         /* down, control, to admins: who is banned. The whole list, in pieces, whenever it changes */
    PM_CASE,         /* down, control, to admins and wardens: one case of the guard as a line of JSON. Numbers and fixed words only */
    PM_COUNT
} proto_msg;

typedef struct proto_hello { u32 version; u64 content; char name[PROTO_NAME]; } proto_hello;
typedef struct proto_welcome { u64 seed; u32 version; sim_rules rules; u8 map /* world_map */, gen; } proto_welcome;
typedef struct proto_ready { u64 terrain, layout; } proto_ready;
typedef struct proto_enter { u32 slot; u64 tick; double time; } proto_enter;   /* tick: the server's count in full; snapshots carry its low half */
/* One player of the list. crew: 0 for none, else the crew's number + 1. role: 0 player, 1 admin, 2 warden. person: their record
 * in sim.people. id: the same in every session on this server and nowhere else; it says nothing of their key. away: they
 * pulled the plug and the body still stands. Sent again when any of it changes. */
typedef struct proto_roster { u32 slot; u8 here, role, away; u16 crew, ping_ms, person; u64 id; char name[PROTO_NAME]; } proto_roster;
enum { CHAT_ALL, CHAT_CREW, CHAT_SERVER /* from the server itself, to this client or to all: `from` is MAX_PLAYERS */, CHAT_KINDS };
typedef struct proto_chat { u32 from; u8 kind; char text[PROTO_CHAT]; } proto_chat;          /* from: the speaker's slot. Up it is not looked at */
typedef struct proto_info {
    char name[PROTO_TITLE], note[PROTO_NOTE]; u16 slots, players; sim_rules rules; u8 locked /* asks a password */, role /* the receiver's */;
    u16 stay, stay_fight;           /* seconds a body stands after its owner left: in peace, and at most after a fight */
} proto_info;
typedef struct proto_pings { u32 count; u8 slot[MAX_PLAYERS]; u16 ms[MAX_PLAYERS]; } proto_pings;
typedef struct proto_admin { char line[PROTO_CHAT]; } proto_admin;
enum { PROTO_BANS = 16, PROTO_CASE = 2048 };
typedef struct proto_bans { u8 first; u32 count; struct { u64 id; char name[PROTO_NAME]; } ban[PROTO_BANS]; } proto_bans;   /* first: forget what you had */
typedef struct proto_case { char json[PROTO_CASE]; } proto_case;
typedef struct proto_hush { u32 tenths; } proto_hush;                                         /* of a second */
typedef struct proto_mates { u32 count; u8 slot[CREW_SIZE]; vec3 pos[CREW_SIZE]; } proto_mates;  /* to the metre */

/* in[0] belongs to tick `seq` of the client's own count, in[1] to the one before. view: the server tick the picture
 * showed when in[0] was sampled, so that the server can look at its world as the player saw it. */
typedef struct proto_input { u32 seq, count, view; sim_input in[PROTO_REPEAT]; } proto_input;

/* The receiver's own body, exact: it is what the client replays its unconfirmed inputs on. */
typedef struct proto_self {
    vec3 pos, vel, ground_normal;
    float stamina, fall_speed, swing, reload, draw;
    u8 grounded, crouching, sprinting, in_water, dead, sleeping, rests, hotbar;      /* rests: sits or lies, which holds the body. OWN_SHOW says how */
} proto_self;
/* ... and what its owner alone gets to know of it, to a tenth */
typedef struct proto_body {
    survival life;
    float carry_weight, carry_max;
    u16 worn[WEAR_COUNT], held;
    vec3 spawn;
} proto_body;
typedef struct proto_world { double time; weather weather; u8 climate_stage; } proto_world;   /* weather: what shows, not what comes next */

/* A player or a creature as others see it. Never a player's health, bag or anything else that is the owner's business.
 * A creature's health goes to whoever fights it or stands near it (AG_VITAL), in VITAL_FULL steps: enough for a bar. */
enum { ACT_GROUNDED = 1, ACT_CROUCH = 2, ACT_DEAD = 4, ACT_AIM = 8, ACT_SWING = 16, ACT_SPRINT = 32, ACT_WATER = 64, ACT_SHOOT = 128, ACT_ASLEEP = 256 };
/* AG_VITAL is no group of its own on the wire: it rides on a creature's AG_ACT, which says in one bit whether it is there */
enum { AG_MOVE = 1, AG_LOOK = 2, AG_GEAR = 4, AG_ACT = 8, AG_ALL = 15, AG_VITAL = 16, AG_COUNT = 5, VITAL_FULL = 127 };
typedef struct net_actor {
    vec3 pos, vel;
    float yaw, pitch;
    u16 def;                        /* creature: its kind. Player: what the hand holds, NONE16 for nothing */
    u16 worn[WEAR_COUNT];           /* players */
    u16 flags;                      /* creatures use the low eight only */
    u8 anim;                        /* creature: clip */
    u32 look;                       /* players, with their gear: look_make in sim/sim.h: what shows, nothing else of the key */
    u8 doing, doing_arg;            /* players: doing_kind and what belongs to it (sim.h) */
    u16 doing_since;                /* the tick it began, its low 16 bits. Never how long ago: that would be news in every snapshot */
    u8 hits, hit_from;              /* players: counts every blow taken; where the last came from: 0 front, 1 right, 2 back, 3 left */
    u8 draw, empty;                 /* players: how far the bow is drawn or the arm is back, 0..15; nothing loaded in the held thing */
    u8 vital, told;                 /* creatures: health, 0 dead .. VITAL_FULL whole, rounded up; told: read from the wire just now */
} net_actor;
/* What a snapshot names: kind in the top bits, index below */
enum { NK_PLAYER, NK_CREATURE, NK_META, NK_KINDS, NK_SHIFT = 12, NK_INDEX = (1 << NK_SHIFT) - 1, META_BODY = 0, META_WORLD = 1 };
enum { SNAP_GONE = 0x80 };          /* in the place of the groups: it left the receiver's world */


/* --- the things of the world: told by the square they stand in, to whoever is near enough (docs/net_protocol.md) --- */
typedef enum thing_kind { TK_PIECE, TK_DEVICE, TK_LINK, TK_BOX, TK_DROP, TK_NODE, TK_COUNT } thing_kind;
enum { THING_GRID = 16, THING_CELLS = THING_GRID * THING_GRID };
static inline u32 thing_cell(vec3 p) {
    const float size = 2 * WORLD_HALF / THING_GRID;
    return (u32)clampi((int)floorf((p.x + WORLD_HALF) / size), 0, THING_GRID - 1) + THING_GRID * (u32)clampi((int)floorf((p.z + WORLD_HALF) / size), 0, THING_GRID - 1);
}
/* One of them, as seen from outside: a device without what its panel shows, a container without what is in it.
 * used 0: it is gone (a node: it is whole again). The fields not sent are left as they are in `t`. */
typedef struct net_thing {
    u32 index; u8 used;
    union { piece piece; device device; link link; container box; drop drop; node_state node; };
} net_thing;
typedef struct proto_things { u32 kind, cell, reset /* forget what you know of this square first */, count; } proto_things;
u32 proto_thing_limit(int kind);                        /* slots there are of that kind */
/* Is slot i something a client has to be told of, and where is it? Nodes and the world's loot are known from the
 * seed: they count only while they are not as the seed made them. Both sides ask this, so that they mean the same square. */
int proto_thing_at(const sim *s, int kind, u32 i, vec3 *pos);

/* --- who is who. A person: name, crew, and the slot while they are in the world. Never where somebody who is away left
 * anything, never an invitation that is another's. A base: who holds it, and whether it is more than a few pieces. --- */
typedef enum folk_kind { FK_PERSON, FK_CREW, FK_BASE, FK_COUNT } folk_kind;
enum { PROTO_FOLK = 96 };       /* entries per message */
typedef struct net_person { u32 index; u8 used, here; u16 slot, crew; char name[NAME_SIZE]; } net_person;
typedef struct net_crew { u32 index; crew c; } net_crew;
typedef struct net_base { u32 index; u8 used, pieces /* 7: or more */; u16 holder /* person + 1 */; } net_base;
typedef struct proto_folk { u32 kind, count; } proto_folk;

/* What flies, burns or lies armed: enough to draw it and to move it on until the next message. Nothing of what it
 * will do when it lands. A message with `all` lists everything near; otherwise those that lie still are left out. */
typedef struct net_shot { u32 index; u8 kind, from_player; u16 owner, item /* a thrown weapon, else NONE16 */; vec3 pos, vel; float gravity; } net_shot;
typedef struct proto_shots { u32 tick, all, count; net_shot shot[PROTO_SHOTS]; } proto_shots;

/* --- what is one's own: PM_OWN is a row of sections, each present or not --- */
enum { OWN_BAG = 1, OWN_CRAFT = 2, OWN_KNOW = 4, OWN_SKILL = 8, OWN_MISC = 16, OWN_BOX = 32, OWN_PANEL = 64, OWN_PERSON = 128, OWN_SHOW = 256, OWN_LEFT = 512, OWN_RAID = 1024,
       OWN_PIPES = 2048, OWN_STOCK = 4096, OWN_ALL = 8191, OWN_PARTS = 13 };
enum { OWN_SLOTS = BAG_SLOTS + WEAR_COUNT };            /* bag first, then what is worn */
typedef struct own_bag { u64 mask; item_stack slot[OWN_SLOTS]; } own_bag;                       /* the slots that changed */
typedef struct own_craft { struct { u16 recipe, count; item_stack inputs[6]; float progress; } q[QUEUE_LEN]; } own_craft;
typedef struct own_know { u8 known[MAX_RESEARCH], studied[MAX_ITEMS]; u32 insight; } own_know;
typedef struct own_misc { u32 bed_piece, open_container, open_device, caves_seen; player_cheats cheats; sim_stats stats; } own_misc;
/* Who one is among the people, and what of that is nobody else's business: who asked one into a crew, whose doors still
 * open after parting, how much one has built, when one may leave a trap. founder_seen: when the crew's founder was last here. */
typedef struct own_person {
    u16 person, crew, invite, grace_crew, grace_person;
    u32 rights, pieces, devices;
    u64 joined, invited, grace_until, unstuck, founder_seen, unstuck_at, fight_until;
} own_person;
/* How one looks oneself, seen from outside */
/* harm, harm_what: while one lies dead, of what (harm_kind in sim.h) */
typedef struct own_show { u32 look; u8 doing, doing_arg, hits, hit_from, harm; u16 harm_what; u64 since, until; float yaw; vec3 stood; } own_show;   /* yaw, stood: only while one rests */
/* Where one's remains lie that still hold something, to the metre: one place for what lies together. Nobody else is told */
enum { OWN_PLACES = 6 };
typedef struct own_left { u32 count; vec3 pos[OWN_PLACES]; } own_left;
/* The raids that concern one: on the base one stands near, on one's own and one's crew's wherever one is. until: the tick
 * the warning or the raid runs out, so that a countdown is no news */
enum { OWN_RAIDS = 3, OWN_RAID_MAX = 15 };
typedef struct own_raid { u32 count; struct { u32 base; u8 raid /* raid_state */; u64 until; vec3 pos; } at[OWN_RAIDS]; } own_raid;
/* The water network of the device one looks at, for the pipe line of building mode: tenths of a litre a minute, litres.
 * dev NONE32: one looks at no device on pipes */
typedef struct own_pipes { u32 dev, made, used, stored, capacity, dirty; } own_pipes;
typedef struct own_box { u32 index, slots, mask; item_stack slot[CONTAINER_SLOTS]; } own_box;   /* the open container, or the open device's */
/* What lies in the chests one draws on from afar (sim/stock.c): those that count now, and of each the slots that changed. A
 * chest that was not on the list before is told in full, one that is not on it any more is forgotten. A chest is on the
 * list only once its contents are told, so a full base comes in several messages. Never a chest that does not count. */
typedef struct own_stock { u32 count; struct { u16 box; u8 slots; u32 mask; } at[STOCK_CHESTS]; item_stack slot[STOCK_CHESTS][CONTAINER_SLOTS]; } own_stock;
typedef struct own_panel {                                                                      /* the open device, inside */
    u32 index;
    float stored, water_stored, temperature, fuel, satisfied, progress, timer;
    struct { u16 recipe, count, who; item_stack inputs[6]; } q[QUEUE_LEN];
} own_panel;

/* Each returns nothing; b->bad says whether the data was sound. Reading never trusts a number: every index is
 * checked against `c` where one is given. */
void proto_hello_x(bitio *b, proto_hello *m);
void proto_welcome_x(bitio *b, proto_welcome *m);
void proto_ready_x(bitio *b, proto_ready *m);
void proto_enter_x(bitio *b, proto_enter *m);
void proto_roster_x(bitio *b, proto_roster *m);
void proto_chat_x(bitio *b, proto_chat *m);
void proto_info_x(bitio *b, proto_info *m);
void proto_pings_x(bitio *b, proto_pings *m);
void proto_admin_x(bitio *b, proto_admin *m);
void proto_bans_x(bitio *b, proto_bans *m);
void proto_case_x(bitio *b, proto_case *m);
void proto_hush_x(bitio *b, proto_hush *m);
void proto_mates_x(bitio *b, proto_mates *m);
void proto_folk_x(bitio *b, proto_folk *m);                          /* the head; count entries of that kind follow */
void proto_person_x(bitio *b, net_person *m);
void proto_crew_x(bitio *b, net_crew *m);
void proto_base_x(bitio *b, net_base *m);
void proto_input_x(bitio *b, proto_input *m);
void proto_self_x(bitio *b, proto_self *m);
void proto_body_x(bitio *b, proto_body *m, const content *c);
void proto_world_x(bitio *b, proto_world *m);
void proto_actor_x(bitio *b, net_actor *a, int kind, u32 groups, const content *c);
void proto_cmd_x(bitio *b, sim_cmd *m);
void proto_event_x(bitio *b, sim_event *e);
void proto_stack_x(bitio *b, item_stack *s, const content *c);
void proto_shots_x(bitio *b, proto_shots *m, const content *c);
void proto_things_x(bitio *b, proto_things *m);                      /* the head; count entries follow */
void proto_thing_x(bitio *b, int kind, net_thing *t, const content *c);
void proto_own_bag_x(bitio *b, own_bag *m, const content *c);
void proto_own_craft_x(bitio *b, own_craft *m, const content *c);
void proto_own_know_x(bitio *b, own_know *m, const content *c);
void proto_own_skill_x(bitio *b, float skill[SKILL_COUNT]);
void proto_own_misc_x(bitio *b, own_misc *m);
void proto_own_person_x(bitio *b, own_person *m);
void proto_own_show_x(bitio *b, own_show *m);
void proto_own_left_x(bitio *b, own_left *m);
void proto_own_raid_x(bitio *b, own_raid *m);
void proto_own_pipes_x(bitio *b, own_pipes *m);
void proto_own_box_x(bitio *b, own_box *m, const content *c);
void proto_own_stock_x(bitio *b, own_stock *m, const content *c);
void proto_stock_apply(stock_told *t, const own_stock *m);    /* what is known once that was told: both sides keep it so */
void proto_own_panel_x(bitio *b, own_panel *m, const content *c);

/* The values the other side will see, so that both sides compute with the same numbers */
void proto_input_snap(sim_input *in);
u64 proto_content_hash(const content *c);
u64 proto_terrain_hash(const terrain *t);
u64 proto_layout_hash(const world_layout *w);
void proto_app_hash(const content *c, u8 out[32]);      /* for the handshake: protocol version and content */
