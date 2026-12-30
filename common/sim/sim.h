/* The whole game state and its rules. No engine, audio or UI calls. Deterministic:
 * the same content, seed, secret, inputs and commands give the same state on every run.
 *
 * Up to MAX_PLAYERS people live in one world. Whatever is personal sits in `player`; every function that acts for
 * somebody takes that player's index as `who`. There is no "current player".
 * A single-player game (rules.online == 0) has exactly player 0 and behaves as it always did: sleeping skips the
 * night and the whole world is one base. An online game never skips time and keeps one base per cluster of pieces. */
#pragma once
#include "sim/content.h"

#define SIM_HZ 60
#define SIM_DT (1.0f / SIM_HZ)
#define SLEEP_RATE 40.0f                  /* single player: day time and body run this much faster while life.sleeping */
enum { MAX_CMDS_TICK = 64, MAX_SIGHT_TICK = 8 /* of them such that need a look: sim_cmd_looks */, MAX_BATCH = 99 /* units of one crafting order */ };
/* Sized for a server with MAX_PLAYERS people. Indices of devices, containers, bases and rooms are kept in 16 bits with
 * NONE16 for "none", so those four stay below 65535. MAX_BASES is how many bases can exist at all: no two share a
 * 2 x 2 block of the squares they are told apart by (build.c), so nobody can use them up. */
enum { BAG_SLOTS = 40, HOTBAR = 8, MAX_PIECES = 65536, MAX_DEVICES = 16384, MAX_LINKS = 32768, MAX_CONTAINERS = 16384, CONTAINER_SLOTS = 32,
       MAX_CREATURES = 1024, MAX_DROPS = 4096, MAX_PROJECTILES = 2048, MAX_EVENTS = 4096, QUEUE_LEN = 6, MAX_ROOMS = 4096, STACK_PARTS = 5,
       MAX_PLAYERS = 128, MAX_BASES = 16384, REFUSALS_EACH = 4, MAX_REFUSALS = (MAX_PLAYERS + 1) * REFUSALS_EACH,
       /* Everybody who ever joined has a record (`person`): MAX_PLAYERS of them can be in the world at a time */
       MAX_PEOPLE = 4096, MAX_CREWS = 1024, CREW_SIZE = 16, NAME_SIZE = 24 };
#define NONE32 0xffffffffu
/* Where a player index is stored or passed and there is none: the world, a creature, a turret. Anything >= MAX_PLAYERS means nobody. */
#define NOBODY 0xffffu
/* Who did it, where harm is dealt (`by`): a player's slot, NOBODY, or BY_PERSON | person for what somebody's turret, trap,
 * mine or fire does, and for somebody who is away. The rules are asked as for that person; credit goes to nobody. */
#define BY_PERSON 0x10000u

static_assert((int)MAX_CAVES <= 32, "player.caves_seen has a bit for each cave");
typedef struct part_ref { u16 item; u8 material, quality; } part_ref;
/* item == NONE16 or count == 0 means empty. Quality 0..100. Durability counts down from item_stats durability. */
typedef struct item_stack {
    u16 item, count, durability, charge;   /* charge: rounds in the magazine, or cell energy */
    u8 quality, material, flags, pad;      /* material: index or 0xff */
    part_ref parts[STACK_PARTS];           /* attached parts, item NONE16 when unused */
} item_stack;
#define EMPTY_STACK ((item_stack){ .item = NONE16, .material = 0xff, .parts = { { NONE16, 0xff, 0 }, { NONE16, 0xff, 0 }, { NONE16, 0xff, 0 }, { NONE16, 0xff, 0 }, { NONE16, 0xff, 0 } } })
static inline int stack_empty(const item_stack *s) { return s->item == NONE16 || s->count == 0; }

typedef struct survival {
    float health, stamina, food, water;    /* 0..100 */
    float body_temp;                       /* Celsius, 37 is fine */
    float wetness, toxicity, radiation;    /* 0..100 */
    float bleeding, infection;             /* 0..100 severity */
    u8 fracture, sheltered, dead, sleeping;
    float air_temp, armor, insulation_cold, insulation_heat; /* derived each tick, for the HUD */
} survival;

typedef struct sim_target { body_kind kind; u32 index; vec3 pos, normal; float distance; } sim_target;
typedef struct sim_stats { u32 kills, crafted, built, harvested, deaths, raids_survived; float distance; } sim_stats;
typedef struct player_cheats { u8 god, noclip, build_free, craft_free; } player_cheats;   /* set by the host, per player */

/* What a body is seen doing beside moving and fighting. For show only: no rule depends on it. */
typedef enum doing_kind { DOING_NONE, DOING_EMOTE /* arg: emote_kind */, DOING_PICKUP, DOING_EAT, DOING_DRINK, DOING_RELOAD, DOING_WORK /* at a bench */,
                          DOING_SIT, DOING_LIE, DOING_COUNT } doing_kind;
typedef enum emote_kind { EMOTE_WAVE, EMOTE_POINT, EMOTE_CHEER, EMOTE_CLAP, EMOTE_SHRUG, EMOTE_SIT,
                          EMOTE_SALUTE, EMOTE_DANCE, EMOTE_YES, EMOTE_NO, EMOTE_TALK, EMOTE_COUNT } emote_kind;
extern const char *const emote_names[EMOTE_COUNT];   /* lower case, as the console and the wheel show them */
extern const float emote_seconds[EMOTE_COUNT];       /* how long each is shown. 0: until something ends it */
extern const float doing_seconds[DOING_COUNT];       /* the same for what is over by itself */

/* A player's look, drawn from their key. Models: char_<man|woman>_<face>_<skin>, hair_<man|woman>_<hair>; gear for her is wear_<name>_w.
 * The number holds the choices and nothing else of the key: bits 0 woman, 1 face, 4 skin, 8 hair, 12 its tint, 16 eyes, 20 shirt, and
 * LOOK_DRAWN, because 0 means that nobody has drawn yet. The counts may grow to what a field holds: any number is a look */
enum { LOOK_FACES = 4, LOOK_SKINS = 3, LOOK_HAIRS = 6, LOOK_HAIR_TINTS = 6, LOOK_EYES = 4, LOOK_SHIRTS = 8, LOOK_DRAWN = 1 << 24, LOOK_MAX = 2 * LOOK_DRAWN - 1 };
static_assert(LOOK_FACES <= 8 && LOOK_SKINS <= 16 && LOOK_HAIRS <= 16 && LOOK_HAIR_TINTS <= 16 && LOOK_EYES <= 16 && LOOK_SHIRTS <= 16);
typedef struct look_parts { u8 woman, face, skin, hair, hair_tint, eyes, shirt; } look_parts;
static inline look_parts look_of(u32 look) {
    return (look_parts){ look & 1, (u8)((look >> 1 & 7) % LOOK_FACES), (u8)((look >> 4 & 15) % LOOK_SKINS), (u8)((look >> 8 & 15) % LOOK_HAIRS),
                         (u8)((look >> 12 & 15) % LOOK_HAIR_TINTS), (u8)((look >> 16 & 15) % LOOK_EYES), (u8)((look >> 20 & 15) % LOOK_SHIRTS) };
}
static inline u32 look_make(look_parts p) {
    return LOOK_DRAWN | (u32)p.woman | (u32)p.face << 1 | (u32)p.skin << 4 | (u32)p.hair << 8 | (u32)p.hair_tint << 12 | (u32)p.eyes << 16 | (u32)p.shirt << 20;
}

/* What took the last of a body's health: the death screen and the line the others read say it (harm_text). what: for a
 * creature its kind + 1, for whatever somebody did, set up or threw the person + 1; 0 when unknown or nobody's */
typedef enum harm_kind { HARM_NONE, HARM_CREATURE, HARM_PLAYER, HARM_TURRET, HARM_TRAP, HARM_BLAST, HARM_FIRE, HARM_FALL, HARM_DROWN, HARM_FOOD,
                         HARM_HUNGER, HARM_THIRST, HARM_COLD, HARM_HEAT, HARM_TOXIN, HARM_ACID, HARM_DUST, HARM_RADIATION, HARM_BLEEDING, HARM_INFECTION,
                         HARM_COUNT } harm_kind;

typedef struct player {
    u8 used, online;                       /* used: the slot belongs to somebody. online: in the world right now */
    u8 id[32];                             /* public key of the owner. Reserved: the server fills it in, the sim only keeps it */
    capsule_state body;
    float yaw, pitch;
    survival life;
    item_stack bag[BAG_SLOTS];             /* the first HOTBAR slots are the hotbar */
    item_stack worn[WEAR_COUNT];
    u8 hotbar, crouching, sprinting, in_water;
    float swing;                           /* seconds until the next attack */
    float reload, draw;                    /* seconds left reloading; bow draw 0..1 */
    float recoil_pitch, recoil_yaw;
    float skill[SKILL_COUNT];              /* 0..100 */
    vec3 spawn;
    u32 bed_piece;                         /* NONE32 without one */
    u32 caves_seen;                        /* bit n: has been in cave n of the ground. Their map shows those */
    /* Hand crafting queue */
    struct { u16 recipe, count; item_stack inputs[6]; float progress; } craft[QUEUE_LEN];
    float carry_weight, carry_max;
    float fall_speed;
    u32 open_container, open_device;       /* NONE32 when closed */
    u8 known[MAX_RESEARCH];                /* 1 researched, 2 blueprint found */
    u8 studied[MAX_ITEMS];                 /* dismantled before */
    u32 insight;                           /* research points */
    player_cheats cheats;
    sim_stats stats;
    sim_target target;                     /* what this player looks at, updated every tick, not saved */
    /* Online only, and no part of a game alone */
    u16 person;                            /* index into sim.people: who this is, also while they are away */
    u8 leaving, spare;                     /* leaving: logged out, the body still stands until vanish_at */
    u64 vanish_at, fight_until;            /* ticks. fight_until: hurt a player or was hurt by one until 5 minutes before */
    u64 since;                             /* the tick they came into the world */
    u64 unstuck_at; vec3 unstuck_pos; float unstuck_health;   /* CMD_UNSTUCK waits until then, standing there unharmed */
    /* How they look and what they are seen doing (doing.c). For show, except that who sits or lies stays put */
    u32 look;                              /* look_make of the choices. 0: nobody asked yet, only in a game alone */
    u8 doing, doing_arg;                   /* doing_kind. arg: which emote; WORK: 1 at a device, 0 in a box; LIE: 1 in a bed, 0 on the ground */
    u8 hits, hit_from;                     /* counts every blow taken, and from where the last came: 0 front, 1 right, 2 back, 3 left */
    u8 blow;                               /* which of a row their last blow was, 0 the first: told with EV_SWING, so that every screen shows the same swing */
    u64 blow_until;                        /* tick. A blow before it follows the last one at once. Neither is saved: a row ends with the game */
    u64 doing_since, doing_until;          /* ticks. until 0: no end of its own */
    u32 seat;                              /* piece they sit or lie on, + 1 */
    float seat_yaw; vec3 stood;            /* where the body faces meanwhile, and where it goes back to */
    u64 seat_pause;                        /* no seat and no bed again before this tick */
    u32 tear; u16 tear_rests; u64 tear_until;   /* the piece they were warned about, how many rest on it, and until when a second click takes it. Not saved */
    /* How they came to harm. Not saved: a death screen does not outlast the game it is shown in */
    u8 harm; u16 harm_what;                /* harm_kind of the death while they lie dead, else of the last blow; and whose or what it was */
    u8 seep; float seep_points;            /* what drains the body most without a blow: hunger, cold, poison ... and by how much a tick */
} player;

/* Somebody who has joined this world at some time: who they are, their crew, and while they are away all that is theirs.
 * Pieces, graves and queued work name their owner by the index of this record, which stays the same for good.
 * References to people in fields added with the crews are index + 1 with 0 for nobody, so that a zeroed struct is nobody's. */
typedef struct person {
    u8 used, gone;                         /* gone: away for longer than rules.decay allows, what they built is ruins */
    u16 slot;                              /* their slot in sim.players, in the world or away, NOBODY once it was given to another */
    char name[NAME_SIZE];                  /* printable ASCII, ends with 0. Written by the player: never trust it, never parse it */
    u16 crew, invite;                      /* crew + 1; the crew that asked them + 1 */
    u16 grace_crew, grace_person;          /* + 1: whose doors still open until grace_until, after parting */
    u32 rights;                            /* (u32)tick when their crew or what they may do last changed */
    u32 pieces, devices;                   /* what they own: counted, not saved */
    u64 seen, played;                      /* tick they were last in the world; ticks spent in it before */
    u64 joined, invited, grace_until, unstuck;   /* ticks: joined the crew, was asked, grace ends, last unstuck */
    player saved;                          /* without a slot: the player as they left, with their key in saved.id */
} person;
/* founder, member: persons, members in the order they joined. changed: (u32)tick of the last coming or going. since: tick it was founded */
typedef struct crew { u8 used, count; u16 founder; u16 member[CREW_SIZE]; char name[NAME_SIZE]; u32 changed; u64 since; } crew;
typedef enum crew_act { CREW_CREATE /* text: name */, CREW_INVITE /* b: person */, CREW_ACCEPT, CREW_DECLINE, CREW_LEAVE, CREW_REMOVE /* b */,
                        CREW_HAND_OVER /* b: the new founder; a member names themselves when the founder is long gone */, CREW_ACTS } crew_act;
typedef enum crew_news { CREW_FOUNDED, CREW_INVITED, CREW_JOINED, CREW_LEFT, CREW_REMOVED, CREW_FOUNDER, CREW_ENDED } crew_news;   /* EV_CREW.id */
/* Who may use a piece, what is in it and what it drives. Crew: its owner and their crew, which without a crew is the owner
 * alone. Beds are built private, all else crew. Taking apart, upgrading and wiring are never for strangers. */
typedef enum lock_kind { LOCK_CREW, LOCK_PRIVATE, LOCK_ALL, LOCK_KINDS } lock_kind;
typedef enum right_kind { RIGHT_USE /* open, switch, drink, sleep, work at */, RIGHT_CHANGE /* take apart, upgrade, wire, filter */, RIGHT_LOCK } right_kind;

typedef struct piece {
    u16 def; u8 used, open, on, room_sides; /* def NONE16 = free slot */
    u16 device;                            /* index into devices or NONE16 */
    u16 owner, base;                       /* owner: the person it belongs to, NOBODY for what the world owns and for ruins. base: index into bases */
    vec3 pos; float yaw;
    float hp, stability;                   /* stability 0..1 */
    u8 lock, spare[3];                     /* lock_kind */
    u32 body, placed;                      /* body: in physics. placed: tick + 1 it was built at, 0: long ago. Neither is saved */
} piece;

/* A cluster of pieces that stand together. Raids are a matter between one base and the people who built it.
 * A single-player game has exactly base 0, which is everything that was ever built. */
typedef enum raid_state { RAID_NONE, RAID_WARNING, RAID_FIRST_WAVE } raid_state;   /* RAID_FIRST_WAVE + n: n more waves were sent */
typedef struct base_state {
    u8 used, raid;                         /* raid: raid_state */
    u16 who;                               /* the player the running raid came for */
    u32 pieces;                            /* how many belong to it */
    float heat, timer;                     /* heat: attention drawn so far. timer: seconds left of the warning or of the raid */
    vec3 pos;                              /* middle of its pieces */
    u16 holder;                            /* person + 1 whose base it is: who founded it. What others build in it is theirs while they are crew */
    u16 taken;                             /* pieces the raiders have broken. Not saved: after loading they count anew */
    u32 changed;                           /* (u32)tick when a lock or an owner in it last changed */
} base_state;

typedef struct device {
    u8 used, kind, active, starved;
    u32 piece;
    u16 container, power_net, water_net, filter;  /* filter: sorter item */
    float stored, water_stored;            /* Wh and litres */
    float temperature, fuel;               /* fuel: seconds left */
    float satisfied;                       /* 0..1 share of demanded power received */
    struct { u16 recipe, count; item_stack inputs[6]; u16 who; /* the player who set it going: their skill, their inputs */ } queue[QUEUE_LEN];
    float progress, timer, aim_yaw, aim_pitch;
    u32 target;                            /* turret: creature index, or TURRET_AT_PLAYER + slot */
    u16 user, spare;                       /* person + 1. Bed: who sleeps here. Station: whose work it last did, see held */
    u32 held;                              /* (u32)tick until which a station is its user's alone */
} device;
#define TURRET_AT_PLAYER 0x10000u
#define STATION_HOLD (300 * SIM_HZ)       /* ticks a station stays its user's after it made something of theirs */

typedef enum link_kind { LINK_POWER, LINK_WATER, LINK_ITEM } link_kind;
typedef struct link { u8 used, kind; u16 a, b; } link;         /* device indices. Items flow a -> b */

typedef struct container { u8 used, slots, looted, kind; u32 owner; item_stack slot[CONTAINER_SLOTS]; vec3 pos; u32 body; u16 player; } container;
/* kind 0 piece, 1 world loot, 2 corpse: owner is a creature, or NONE32 for what a dead player left, which alone uses pos (saved),
 * body (not saved) and player (whose it was: only they may open it unless rules.pvp). BODY_LOOT owner = container index */

/* gone: 1 felled or taken, what is left of it stands (a stump). 2 cleared away, nothing stands: it was in the way of
 * what somebody built. Either comes back by the same rule */
enum { NODE_FELLED = 1, NODE_CLEARED = 2 };
typedef struct node_state { float hp; float respawn; u32 body; u8 gone; } node_state;   /* parallel to layout.nodes */

typedef enum creature_mode { CM_IDLE, CM_WANDER, CM_ALERT, CM_CHASE, CM_ATTACK, CM_FLEE, CM_SEARCH, CM_RAID, CM_DEAD } creature_mode;
typedef struct creature {
    u8 used, mode, raid, anim;             /* anim: 0 idle 1 walk 2 run 3 attack 4 hit 5 die */
    u16 def, group;
    u16 target, base;                      /* target: the player it has noticed or goes for, NOBODY without. base: what a raider came for */
    capsule_state body; float yaw, target_yaw;
    float hp, timer, attack_timer, anim_time, stun, burn;
    vec3 goal, home;
    u32 target_piece, body_id;
} creature;

typedef struct drop { u8 used, spare; item_stack stack; u16 from; /* person + 1 who threw it down by hand */ vec3 pos, vel; float age; } drop;
/* PROJ_FIRE is a burning patch and PROJ_MINE a mine, both lie still. from_player: 0 creature, 1 player, 2 turret. owner: that person, or NOBODY */
typedef enum projectile_kind { PROJ_ARROW, PROJ_BULLET, PROJ_SPEAR, PROJ_GRENADE, PROJ_ROCKET, PROJ_FLAME, PROJ_PLASMA, PROJ_MOLOTOV, PROJ_MINE, PROJ_FIRE } projectile_kind;
typedef struct projectile { u8 used, from_player, damage_type, kind; vec3 pos, vel; float damage, penetration, blast, life, gravity; u16 item, owner;
                            u16 creature, spare; /* a creature's shot: its kind + 1, for the record of a death. Not saved */
                            item_stack thrown; /* a thrown weapon itself, to pick up again */ } projectile;
typedef struct room { u8 used, airtight, heated; u16 cells; vec3 min, max; float temperature, clean; } room;

/* What just happened, for sound, particles, messages and statistics. Cleared at the start of each tick.
 * who: the player it is about (the one who swings, eats, gets hurt), NOBODY for the rest.
 * to: who gets to know: one player, TO_NEAR for whoever is around pos, TO_ALL for everybody.
 * Nothing in an event may tell what the dice will do next: no rng state, no secret. */
#define TO_NEAR 0xfffeu
#define TO_ALL 0xffffu
#define EVENT_RANGE 160.0f                 /* TO_NEAR reaches this far */
typedef enum event_kind {
    EV_NONE, EV_MESSAGE /* text */, EV_PICKUP, EV_CRAFTED, EV_CRAFT_FAILED, EV_RESEARCHED, EV_SKILL_UP, EV_ITEM_BROKE,
    EV_SWING, EV_HIT_NODE, EV_NODE_GONE, EV_HIT_CREATURE, EV_HIT_PIECE, EV_HIT_GROUND, EV_CREATURE_DIED, EV_CREATURE_CALL, EV_CREATURE_ATTACK,
    EV_SHOT, EV_DRY_FIRE, EV_RELOAD, EV_BEAM /* pos -> pos2 */, EV_EXPLOSION, EV_PLAYER_HURT, EV_PLAYER_DIED, EV_FOOTSTEP, EV_JUMP, EV_LAND, EV_SPLASH,
    EV_PIECE_PLACED, EV_PIECE_REMOVED, EV_PIECE_COLLAPSED, EV_PIECE_UPGRADED, EV_DOOR, EV_SWITCH, EV_LINKED, EV_EAT, EV_DRINK, EV_HEAL, EV_EQUIP,
    EV_RAID_START, EV_RAID_END, EV_WEATHER, EV_OBJECTIVE, EV_GAME_WON,
    EV_LOCK /* index piece, id lock_kind */, EV_CREW /* to one member: index crew, id crew_news, value the person it is about, text their name (invited: the crew's) */,
    EV_PLAYER_GONE /* who: the slot whose body vanished */, EV_COUNT } event_kind;
typedef struct sim_event { u16 kind, id; u32 index; vec3 pos, pos2; float value; u16 who, to; char text[64]; } sim_event;

typedef enum cmd_kind {
    CMD_NONE,
    /* bag slots: 0..BAG_SLOTS-1 bag, 100+n worn, 200+n slot of the open container */
    CMD_MOVE_STACK /* a from, b to, n count (0 all) */, CMD_DROP_STACK /* a slot, n */, CMD_USE_ITEM /* a slot */, CMD_SELECT_HOTBAR /* a */,
    CMD_QUICK_MOVE /* a slot: bag <-> open container or worn */, CMD_SORT_BAG,
    CMD_CRAFT /* a recipe, n count, b device or NONE32 for hand; slots[] optional wish per input: a bag slot, or a kind of thing in the chests (stock_wish) */, CMD_CRAFT_CANCEL /* a queue index, b device */,
    CMD_ATTACH_PART /* a weapon slot, b part slot in bag */, CMD_DETACH_PART /* a weapon slot, b index in parts */,
    CMD_REPAIR /* a slot */, CMD_DISMANTLE /* a slot */, CMD_RESEARCH /* a research */,
    CMD_BUILD /* a piece def, pos, yaw */, CMD_UPGRADE_PIECE /* a piece */, CMD_REPAIR_PIECE /* a */, CMD_REMOVE_PIECE /* a */,
    CMD_USE_PIECE /* a: door, bed, open container or station */, CMD_CLOSE, CMD_TOGGLE_DEVICE /* a device */,
    CMD_LINK /* a, b devices, n link_kind */, CMD_UNLINK /* a device */, CMD_SET_FILTER /* a device, b item */,
    CMD_INTERACT /* whatever sim_target points at */, CMD_RELOAD, CMD_RESPAWN, CMD_SLEEP,
    /* Online only */
    CMD_LOCK /* a piece, b lock_kind */, CMD_CREW /* a crew_act, b person, text */, CMD_UNSTUCK /* to the shore, after standing still unharmed */,
    CMD_EMOTE /* a emote_kind */,
    CMD_COUNT } cmd_kind;
/* who: the player that gives the order. trusted: the host's own console, which may place and connect things from
 * anywhere; it skips the checks of sim_cmd_check and claim_problem (but see console_problem). Whoever takes commands
 * off the network sets it to 0. */
typedef struct sim_cmd { u16 kind; u8 who, trusted; u32 a, b, n; vec3 pos; float yaw; u16 slots[6]; char text[NAME_SIZE]; /* need not end with 0 */ } sim_cmd;

/* Held controls, sampled once per tick */
typedef struct sim_input { float move_x, move_z; float yaw, pitch; u8 jump, sprint, crouch, attack, aim; } sim_input;

typedef struct sim_cheats { u8 no_ai, no_weather, pad[2]; } sim_cheats;             /* for the whole world */
/* online: more than one player may join, nights are never slept away, bases are clusters. pvp: players can hurt each
 * other. raze: players can damage what others built. decay: days of the server's running time after which what somebody
 * built who never came back (nor anybody of their crew) turns to ruins that anybody may take and that fall apart; 0 never.
 * All are off unless the host says otherwise. */
typedef struct sim_rules { u8 online, pvp, raze, decay; } sim_rules;

/* A command or an input that was not carried out as sent. server/guard reads these; the sim only reports.
 * `late` tells the two kinds apart: 0 = a correct client could never have sent this (NaN, index out of range, a
 * slot of a container it has not opened), 1 = it can happen to an honest player through delay (the crate was just
 * taken apart, the player died a moment ago, somebody shut the door in between). */
typedef enum refusal_reason {
    REFUSE_NONE,
    REFUSE_VALUE,                          /* not a number, out of range, a flag that is neither 0 nor 1, an unknown command */
    REFUSE_INDEX,                          /* slot, recipe, research, piece def, link kind or player outside what exists */
    REFUSE_REACH_FAR,                      /* a place to build at so far out of reach that no delay explains it */
    REFUSE_FLOOD,                          /* more commands in one tick than any client sends (MAX_CMDS_TICK) */
    REFUSE_NOT_YOURS,                      /* taking apart, wiring, locking or working what is another's, with nothing about who may having
                                              changed for seconds: a correct client shows no such choice (sim_may) */
    REFUSE_DEAD,                           /* late: dead, only respawning is left */
    REFUSE_GONE,                           /* late: the piece, device or container is not there (any more) */
    REFUSE_REACH,                          /* late: a little too far away */
    REFUSE_SIGHT,                          /* late: something solid stands in between */
    REFUSE_NOT_OPEN,                       /* late: the device, container or slot is not of what this player has open */
    REFUSE_LOCKED,                         /* late: locked, another's, or somebody's work is in it. Trying a handle is no offence, and
                                              neither is the same as REFUSE_NOT_YOURS right after a lock, a crew or an owner changed */
} refusal_reason;
#define REFUSE_FIRST_LATE REFUSE_DEAD
typedef struct sim_refusal { u64 tick; u16 who; u8 cmd /* cmd_kind, CMD_NONE for the held input, 0xff for a kind there is not */, reason, late, pad[3]; } sim_refusal;

typedef struct sim {
    /* Set by sim_create, not part of the save */
    const content *c;
    terrain *ground;
    world_layout *layout;
    phys *phys;
    box *lean_boxes;                       /* of the props and nodes that lie on slopes, see prop_boxes. Made with the physics */
    struct node_lean *node_leans;          /* which of them are a node's: nodes.c */
    sim_event events[MAX_EVENTS]; int event_count;
    sim_refusal refusals[MAX_REFUSALS]; int refusal_count;   /* of this tick, like events */
    u32 refusals_lost;                     /* beyond REFUSALS_EACH for one player in one tick: counted here, never reset */
    u8 cmd_load[MAX_PLAYERS], sight_load[MAX_PLAYERS];     /* commands each player gave this tick, and those that need a look */
    u8 refusal_load[MAX_PLAYERS + 1];      /* refusals listed for each this tick; the last entry is for orders in nobody's name */
    /* 0: nothing to do. 1: look at everything again (set by anybody, as after loading). 2: build.c and rooms.c know
     * which bases they still have to work on; structure_dirty stays 2 until the last piece has settled or fallen */
    int structure_dirty, network_dirty, rooms_dirty;
    int base_top;                          /* one past the highest used base, kept by build.c */
    int piece_free, device_free, container_free, drop_free;   /* no free slot lies below these: where the search for one begins.
                                              Whoever empties a slot by hand lowers them (sim_tops sets them to 0) */
    u32 near_serial;                       /* goes up whenever a creature or a drop takes a slot: near.c */
    struct build_work *build_work;         /* build.c's and rooms.c's own: what they know beyond the saved state, made when first
                                              needed, thrown away by sim_rebuild */
    struct rooms_work *rooms_work;
    struct near_work *near_work;
    struct stock_work *stock_work;         /* stock.c's: where the chests stand */
    struct stock_told *stock_told;         /* 0 on a host, which knows. A client's world: the chests it was told the contents of */
    struct sim_stamps *stamps;             /* 0 until sim_stamps_on: when each thing last changed for others to see (stamps.c) */
    int creature_top, drop_top, projectile_top;   /* one past the highest slot that may be used: loops stop here. Whoever fills
                                              a slot by hand (tests) raises them or calls sim_tops */
    u8 hold[MAX_PLAYERS];                  /* a server sets this for bodies it moves itself, input by input as they arrive: sim_tick leaves
                                              their player_tick and weapon_tick out. All zero in a game of one's own */
    u16 launched[32]; u8 launched_count;   /* what flew off since a server last set the count to 0: it lets shots catch up (sim_shot_step) */
    struct base_cell *base_cells;          /* online: which base stands where, derived from the pieces by build.c. 0 until needed */
    u32 derived_key;                       /* names this sim in the static caches of network.c and rooms.c, 0 until used */
    /* Saved */
    u64 seed, tick;
    double time;                           /* seconds of game time since day 0 midnight */
    u64 secret;                            /* seeds every roll that is not map generation. Equal to seed in single player; a server
                                              draws a random one. Never leaves the host: not in events, not in anything sent to clients */
    rng rng;                               /* nor does this */
    weather weather;
    sim_rules rules;
    sim_cheats cheats;
    u8 gen;                                /* the ground's. Here too, because a copy to save from has no ground to ask */
    u8 climate_stage;                      /* 0..5 repairs done, 5 wins the game. One station for everybody */
    player players[MAX_PLAYERS]; int player_top;   /* one past the highest used slot */
    base_state bases[MAX_BASES];
    piece pieces[MAX_PIECES]; int piece_top;     /* one past the highest used slot */
    device devices[MAX_DEVICES]; int device_top;
    link links[MAX_LINKS]; int link_top;
    container containers[MAX_CONTAINERS]; int container_top; /* the first layout.loot_count belong to the world's loot spawns */
    node_state nodes[MAX_NODES];
    int nodes_known;                       /* as many of the layout's nodes the game has seen: a loaded one may be older than the trees behind them */
    creature creatures[MAX_CREATURES];
    drop drops[MAX_DROPS];
    projectile projectiles[MAX_PROJECTILES];
    room rooms[MAX_ROOMS]; int room_count;
    struct { u16 person /* + 1 */; char name[NAME_SIZE]; u64 tick; } climate_by[5];   /* who brought each part of the climate station */
    u8 rights_dirty;                       /* crews changed: people.c looks once at who owns what in whose base */
    crew crews[MAX_CREWS];
    int people_top;                        /* one past the highest used record */
    person people[MAX_PEOPLE];             /* last: a copy takes only the used part */
} sim;

/* --- sim.c --- */
sim *sim_create(const content *c, u64 seed, world_map map, int gen); /* generates the world and a new single-player game with player 0 */
sim *sim_create_on(const content *c, u64 seed, terrain *t);/* same with a ready terrain, takes ownership. The map and its gen are the terrain's */
void sim_destroy(sim *s);
/* inputs[i] is what player i holds; players past input_count stand still. Every command names its player in cmd->who.
 * Inputs are cleaned and commands checked on the way in (sim_input_clean, sim_cmd_check); what fails is listed in s->refusals. */
void sim_tick(sim *s, const sim_input *inputs, int input_count, const sim_cmd *cmds, int cmd_count);
/* Where a tick's time goes: while sim_lap points somewhere, sim_tick adds the nanoseconds of each part there (bench_sim) */
typedef enum tick_part { PART_COMMANDS, PART_PLAYERS, PART_SURVIVAL, PART_CRAFT, PART_NETWORK, PART_BUILD, PART_ROOMS, PART_NODES, PART_CREATURES, PART_COMBAT,
                         PART_ITEMS, PART_STAMPS, PART_COUNT } tick_part;
extern u64 *sim_lap;
u64 sim_hash(const sim *s);                                /* of the saved state */
/* The state as it is now, to save from while the game goes on (a server does that on another thread). `into` is the
 * caller's, sizeof(sim) bytes, best written to once before so that the machine has the memory at hand; it has nothing of
 * what is derived, shares the content and the layout, which nobody changes while a game runs, and is good for sim_save
 * and sim_hash and nothing else: slots of devices and containers above their tops are not copied. Never sim_destroy it. */
void sim_copy_state(const sim *s, sim *into);
sim_event *sim_emit(sim *s, event_kind kind, vec3 pos, u32 index, u16 id, float value);            /* to whoever is near. Never null */
sim_event *sim_emit_by(sim *s, u32 who, event_kind kind, vec3 pos, u32 index, u16 id, float value); /* same, about that player */
sim_event *sim_emit_to(sim *s, u32 who, event_kind kind, vec3 pos, u32 index, u16 id, float value); /* for that player alone */
void sim_message(sim *s, u32 who, const char *fmt, ...) __attribute__((format(printf, 3, 4)));       /* text for one player */
void sim_message_at(sim *s, vec3 pos, const char *fmt, ...) __attribute__((format(printf, 3, 4)));  /* text for whoever is near pos */
int sim_event_for(const sim *s, const sim_event *e, u32 who);    /* does this player get to know of it? */
void sim_rebuild(sim *s);                                  /* after loading: physics bodies, networks, rooms */
void sim_tops(sim *s);                                     /* counts creature_top, drop_top and projectile_top again from the slots */
float sim_rate(const sim *s);                              /* how fast time runs now: SLEEP_RATE while the single player sleeps, else 1 */

/* Players. A slot keeps its bag, skills, research and bed while its owner is away; when all slots are taken and somebody
 * comes, the one away longest moves into their record (person.saved) and gives the slot up. */
static inline int player_active(const sim *s, u32 who) { return who < MAX_PLAYERS && s->players[who].used && s->players[who].online; }
void sim_go_online(sim *s);                                /* from now on others may join; bases are told apart. No way back */
void player_start(sim *s, u32 who);                        /* sim.c: that slot becomes a newcomer at the shore, clear of everybody else */
vec3 player_shore(const sim *s, u32 who);                  /* a free spot there */
/* The camp where everybody begins is safe, so that whoever is new can learn in peace: only prey and raids come within
 * CAMP_SAFE of its middle, nothing else minds who is in there, and the ground is clean. The first supplies and the
 * nearest trees lie inside. Weather spares newcomers in the camp, for NEWCOMER_TICKS in the world. */
#define CAMP_SAFE 60.0f
#define START_CLEAR 40.0f                                  /* online nothing is built this close to where newcomers stand */
static_assert(CAMP_SAFE >= START_CLEAR + 15);              /* so that the first fire has a safe place too */
enum { NEWCOMER_TICKS = 10 * 60 * 60 };
static inline int at_camp(const sim *s, vec3 pos) {
    if (!s->layout || !s->layout->poi_count || s->layout->pois[0].kind != POI_START) return 0;
    const float x = pos.x - s->layout->pois[0].pos.x, z = pos.z - s->layout->pois[0].pos.z;
    return x * x + z * z < CAMP_SAFE * CAMP_SAFE;
}
static inline u64 player_ticks(const sim *s, u32 who) {    /* how long they have been in this world, all their visits together */
    const player *const p = &s->players[who];
    return (s->rules.online && p->person < MAX_PEOPLE ? s->people[p->person].played : 0) + (s->tick - p->since);
}
static inline int weather_spares(const sim *s, u32 who) { return player_ticks(s, who) < NEWCOMER_TICKS && at_camp(s, s->players[who].body.pos); }

/* --- people.c: who is who, crews, and what belongs to whom --- */
static inline u32 person_of(const sim *s, u32 who) { return who < MAX_PLAYERS && s->players[who].used ? s->players[who].person : NOBODY; }
static inline u32 base_holder(const sim *s, u32 base) { return base < MAX_BASES && s->bases[base].used && s->bases[base].holder ? s->bases[base].holder - 1u : NOBODY; }
u32 person_slot(const sim *s, u32 person);                 /* their slot while they are in the world, else NOBODY */
player *person_state(sim *s, u32 person);                  /* what is theirs, in a slot or put away. 0 for nobody */
int friends(const sim *s, u32 person_a, u32 person_b);     /* the same, or of one crew */
/* Somebody connects. id: their public key, which the caller has proven; name: what they call themselves, cleaned here.
 * Known and away: back where they left with all they had, or at the nearest free spot. Known and still standing there
 * (sim_player_logout): they take the body over as it is. New: a newcomer at the shore. Returns the slot, or -1: every
 * slot is in the world, no room for another record, or a game alone. */
int sim_player_join(sim *s, const u8 id[32], const char *name);
/* They disconnected. The body stays for 30 seconds, or until 5 minutes after their last fight with another player, and
 * can be hurt by what the rules let hurt it; when it goes is fixed here and nothing done to them moves it. Then the sim
 * takes them out as sim_player_leave does (EV_PLAYER_GONE); dead by then, the grave stays. */
void sim_player_logout(sim *s, u32 who);
int sim_player_add(sim *s);                                /* a newcomer without a key (tests, bots; a server sets players[].id after it). Slot or -1 */
void sim_player_leave(sim *s, u32 who);                    /* out of the world at once, nothing of theirs is touched: a kick, a ban */
int sim_player_return(sim *s, u32 who);                    /* the one of that slot back where they left, or the nearest free spot. 0: nobody's slot */
int sim_name_clean(char out[NAME_SIZE], const char *in, size_t size);   /* printable ASCII, single spaces, no ends. Returns the length */
/* The one rule for what is built: may that player do this to that piece? A client asks the same of what it knows and
 * offers nothing else; alone everything is yours. */
int sim_may(const sim *s, u32 who, u32 piece, right_kind what);
u32 piece_whose(const sim *s, u32 piece);                  /* the person it belongs to by that rule, else NOBODY */
int sim_rights_fresh(const sim *s, u32 who, u32 piece);    /* did anything that decides sim_may change in the last seconds? */
u32 station_user(const sim *s, u32 device);                /* the person whose work is in it or was until a moment ago, else NOBODY */
/* May that player have the panel of this device open: a crate, a station? Yes with the right to use it while nobody's
 * work is in it, for whoever's work is in it (to fetch it, whatever the lock says by now), and always for its owner. */
int sim_may_open(const sim *s, u32 who, u32 device);
void station_left(sim *s, u32 who);                        /* they close the station they had open: with no work left in it, it is free again */
const char *claim_problem(const sim *s, u32 who, vec3 pos, int def);   /* why that player may not build there, 0 if they may */
/* The same for the console, which only may not make one base of two people's. owner: whose the piece will be, theirs or,
 * on a stranger's ground, that one's */
const char *console_problem(const sim *s, u32 who, vec3 pos, u32 *owner);
/* why, as claim_problem said it for that place, with the name of whose ground it is where it is about that: in text or why itself */
const char *claim_named(const sim *s, u32 who, vec3 pos, const char *why, char *text, size_t size);
void person_look(player *p);                               /* gives a look to whoever has none yet */
void person_key(player *p, const u8 id[32]);               /* this player is the one with that key */
void people_first(sim *s);                                 /* sim.c: the record of player 0 of a new game */
void people_recount(sim *s);                               /* what everybody owns, from the pieces */
void people_tick(sim *s);                                  /* bodies that vanish, unstuck, who owns what after crews changed, decay */
void people_command(sim *s, u32 who, const sim_cmd *cmd);  /* lock, crew, unstuck */
void person_bed(sim *s, u32 person, u32 piece);            /* their bed is that piece now (NONE32: none): the one place that says so */
void fight_mark(sim *s, u32 by, u32 victim);               /* a player harmed another, or (victim NOBODY) what is another's */
u32 player_nearest(const sim *s, vec3 pos, float range, float *dist);   /* living online player, NONE32 when none is that near */
int player_near(const sim *s, vec3 pos, float range);      /* is any online player, dead or alive, that near? */
int may_hurt(const sim *s, u32 by, u32 victim);            /* the one place that asks rules.pvp: may `by` damage player `victim`? Crews spare their own */
int may_break(const sim *s, u32 by, u32 piece);            /* and rules.raze: may `by` damage that piece? Taking apart is sim_may */

/* What comes in from outside. */
int sim_input_clean(sim_input *in);                        /* finite, in range, flags 0 or 1. Returns 1 when something had to be fixed */
/* Is this an order player cmd->who could give right now? 0 = carry it out, else why not. May narrow the command (counts). */
refusal_reason sim_cmd_check(const sim *s, sim_cmd *cmd);
int sim_cmd_looks(const sim_cmd *cmd);                     /* checking it may cost rays */
int sim_cmd_changes(const sim_cmd *cmd);                   /* does it change what is somebody's: remove, upgrade, wire, lock? Honest clients ask sim_may first */
void sim_refuse(sim *s, u32 who, cmd_kind cmd, refusal_reason why);
void sim_set_secret(sim *s, u64 secret);                   /* a server, right after sim_create: dice nobody can work out from the map seed */
void sim_stir(sim *s, u64 entropy);                        /* ... and now and then fresh randomness on top */

/* --- items.c: stacks and containers --- */
item_stack stack_make(const content *c, int item, int count, int quality);   /* full durability, item's own material */
void stack_stats(const content *c, const item_stack *s, item_stats *out);    /* material, quality and parts applied */
int stack_same(const item_stack *a, const item_stack *b);                    /* may merge */
int slots_add(const content *c, item_stack *slots, int n, item_stack *in);   /* moves what fits, returns what is left */
int slots_count(const item_stack *slots, int n, int item);
int slots_take(item_stack *slots, int n, int item, int count);               /* returns taken */
item_stack *slot_ptr(sim *s, u32 who, u32 slot);                             /* CMD_* slot numbering, 0 when invalid */
typedef enum water_kind { WATER_NONE, WATER_FRESH, WATER_SALT } water_kind;
water_kind water_ahead(const sim *s, u32 who, vec3 *at);                     /* open water they look at within reach, or stand in. at may be 0 */
int vessel_room(const sim *s, u32 who);                                      /* how much more goes into their vessels, -1: none in the hand */
int player_give(sim *s, u32 who, item_stack st);                             /* drops the rest at the feet, returns count kept */
void drop_spawn(sim *s, item_stack st, vec3 pos, vec3 vel);
void container_closed(sim *s, u32 container);                                /* it is going away: nobody has it open any more */
int container_open(const sim *s, u32 container);                             /* does anybody have it open? */
void items_command(sim *s, u32 who, const sim_cmd *cmd);
void items_tick(sim *s);                                                     /* drops, carried weight, spoilage */

/* --- craft.c, research.c --- */
/* stock.c: material taken straight from the chests. A chest counts for a player who is within STOCK_RANGE of it, if it is
 * for storing only, and online if it stands in a base of theirs or their crew's and is not private to another. */
#define STOCK_RANGE 40.0f
enum { STOCK_CHESTS = 32, STOCK_KINDS = 256 };
typedef struct stock_kind { item_stack like; u32 count; } stock_kind;        /* like: the nearest such stack */
/* The chests that count, nearest first, and what is in them by kinds. Good until anything in the world changes */
typedef struct stock_list { int chests, kinds; u16 box[STOCK_CHESTS]; u8 slots[STOCK_CHESTS]; const item_stack *in[STOCK_CHESTS]; stock_kind kind[STOCK_KINDS]; } stock_list;
/* What a client was told: containers, and what is in them. Kept apart from sim.containers, whose slots are true only while open */
typedef struct stock_told { int count; u16 box[STOCK_CHESTS]; u8 slots[STOCK_CHESTS]; item_stack slot[STOCK_CHESTS][CONTAINER_SLOTS]; } stock_told;
int stock_chests(const sim *s, u32 who, vec3 from, u16 out[STOCK_CHESTS]);   /* containers, nearest first. Returns how many */
void stock_open(const sim *s, u32 who, stock_list *k);                            /* from where that player stands */
int stock_alike(const item_stack *a, const item_stack *b);                   /* one kind of thing, whatever its quality and wear */
int stock_count(const stock_list *k, int item);
int stock_take(sim *s, const stock_list *k, const item_stack *like, int count);   /* from the nearest chest first, returns taken */
/* Is a share of that cost missing in bag and chests together? 1: out says what, "Needs 4 Stone, 1 missing" */
int stock_lacks(const sim *s, u32 who, const stock_list *k, const amount *cost, int count, float share, char *out, size_t size);
void stock_pay(sim *s, u32 who, const stock_list *k, const amount *cost, int count, float share);   /* the bag first. Ask stock_lacks before */
void stock_built(sim *s, u32 device);                                        /* build.c: a device came, or is about to go from pos */
void stock_gone(sim *s, u32 device, vec3 pos);
void stock_forget(sim *s);
/* sim_cmd.slots: a kind of thing in the chests, by item and material. Chests have no numbers that stay the same as one walks */
static inline u16 stock_wish(const item_stack *st) { return (u16)(BAG_SLOTS + st->item * (MAX_MATERIALS + 1) + (st->material < MAX_MATERIALS ? st->material : MAX_MATERIALS)); }
static_assert(BAG_SLOTS + MAX_ITEMS * (MAX_MATERIALS + 1) < NONE16);
static inline int stock_wished(u16 wish) { return wish >= BAG_SLOTS && wish < BAG_SLOTS + MAX_ITEMS * (MAX_MATERIALS + 1); }

/* k in all of these: what the chests hold, from stock_open, or 0 to look now */
int recipe_known(const sim *s, u32 who, int recipe);
int ingredient_matches(const content *c, const ingredient *g, const item_stack *st);
int ingredient_have(const sim *s, u32 who, int recipe, const ingredient *g, u32 device, const stock_list *k);  /* in the bag, the chests and the station the recipe is made at */
int ingredient_stored(const content *c, const ingredient *g, const stock_list *k);   /* of those, in the chests. k is not 0 */
u32 recipe_place(const sim *s, int recipe, u32 device);                      /* where it is made with that device open: a workbench also makes what hands make. NONE32: by hand */
int recipe_can(const sim *s, u32 who, int recipe, u32 device, const stock_list *k, const char **why);      /* why: short reason, static text */
int recipe_most(const sim *s, u32 who, int recipe, const u16 slots[6], u32 device, const stock_list *k, int most);     /* how many units the material is enough for, up to `most` */
int recipe_preview(const sim *s, u32 who, int recipe, const u16 slots[6], u32 device, const stock_list *k, item_stack *out); /* what crafting now would give */
void craft_command(sim *s, u32 who, const sim_cmd *cmd);
void craft_tick(sim *s);                                                     /* hand queues and station queues */
int research_can(const sim *s, u32 who, int research, const char **why);
void research_command(sim *s, u32 who, const sim_cmd *cmd);
void skill_gain(sim *s, u32 who, skill_kind k, float amount);                /* nobody: nothing */
int research_learn(sim *s, u32 who, u32 slot);                               /* uses up a blueprint */

/* --- survival.c --- */
void survival_tick(sim *s);                                                  /* every player's body */
/* Armour applied. by: the player who did it, BY_PERSON | person, or NOBODY. how, what: for the record, see harm_kind; what is a creature's kind
 * for HARM_CREATURE, and else worked out from `by` */
void player_damage(sim *s, u32 who, float amount, damage_type type, vec3 from, u32 by, harm_kind how, u32 what);
void player_respawn(sim *s, u32 who);
int consume_item(sim *s, u32 who, u32 slot);
void player_hurt(sim *s, u32 who, float amount, vec3 from, harm_kind how);   /* ignores armour: falls, drowning, bad food. HARM_NONE: the console */
/* The words for it. name 0: as the dead read it ("Killed by a wolf"), else as the others do ("Ada was killed by a wolf"). "" when nothing is known */
void harm_text(const sim *s, u32 how, u32 what, u32 victim_person, const char *name, char *out, size_t size);

/* --- player.c: movement, aiming, target --- */
void player_tick(sim *s, u32 who, const sim_input *in);
vec3 player_eye(const sim *s, u32 who);
/* doing.c */
u32 sim_look_of(const u8 id[32]);                                            /* the look that goes with a key, the same everywhere, never 0 */
int piece_is_seat(const content *c, u32 def);
int player_rests(const player *p);                                           /* sits or lies: the body stays where it is */
void player_do(sim *s, u32 who, doing_kind what, u32 arg, float seconds);    /* 0 seconds: no end of its own */
void player_sit(sim *s, u32 who, u32 piece);
void player_lie(sim *s, u32 who);
void player_rise(sim *s, u32 who);                                           /* ends whatever it is; the body goes back where it stood */
void player_emote(sim *s, u32 who, u32 emote);
void player_deed(sim *s, u32 who, cmd_kind kind);                            /* another deed ends an emote */
void doing_hit(sim *s, u32 who, vec3 from);
void doing_tick(sim *s, u32 who, const sim_input *in);
void player_command(sim *s, u32 who, const sim_cmd *cmd);                    /* interact, use piece, close, sleep */
void player_drop_corpse(sim *s, u32 who);                                    /* bag, worn items and queued inputs into corpse containers */
void raid_took(sim *s, u32 base);                                            /* raiders broke one of its pieces */
const char *cold_bed(const sim *s, u32 who, vec3 pos);                       /* why it is too cold for that player to sleep there, or 0 */
const char *danger_near(const sim *s, u32 who);                              /* what keeps that player from sleeping, or 0 */
int raid_near(const sim *s, vec3 pos);                                       /* a raid is on at a base around here */
const base_state *raid_at(const sim *s, vec3 pos);                           /* ... and which: the most advanced one, or 0 */

/* --- build.c, network.c, rooms.c --- */
typedef struct placement { vec3 pos; float yaw; int ok; const char *why; float stability; } placement;
void build_snap(const sim *s, u32 who, int piece_def_index, vec3 aim_origin, vec3 aim_dir, float yaw, placement *out); /* for the ghost preview, and re-checked by CMD_BUILD */
void build_command(sim *s, u32 who, const sim_cmd *cmd);
void build_tick(sim *s);                                                     /* stability, collapse, weather wear, doors */
void piece_damage(sim *s, u32 piece, float amount, damage_type type, u32 by); /* by: the player who did it, BY_PERSON | person, or NOBODY. Asks may_break */
void piece_wear(sim *s, u32 piece, float share);                             /* loses that share of its full health, whatever it is made of */
void piece_destroy(sim *s, u32 piece, u32 salvage_to);                       /* salvage_to: the player who gets the refund, NOBODY: none */
vec3 piece_center(const sim *s, u32 piece);                                  /* the middle of its model where it stands */
vec3 build_center(const sim *s, int def, vec3 pos);                          /* the same for a piece that is only planned */
/* How far that player's eye is from a piece, or from a place to build one: to its foot or its middle, whichever is nearer */
float piece_reach(const sim *s, u32 who, u32 piece);
float build_reach(const sim *s, u32 who, int def, vec3 pos);
#define PIECE_REACH 7.5f                   /* using, mending and removing work within this */
#define BUILD_REACH 7.0f                   /* and building within this */
#define DRINK_COOLS 0.015f                 /* degrees a point of drink takes off an overheated body */
#define USE_REACH 3.2f                     /* E works on what is looked at within this */
#define AIM_REACH 6.5f                     /* a piece is looked at from as far as it can be placed: to name, link, mend or remove it */
static inline int target_far(const sim_target *t) { return t->kind == BODY_PIECE && t->distance > USE_REACH; }
enum { TEAR_SECONDS = 5 };                 /* for the second click that removes what others rest on */
int build_rests(const sim *s, u32 index);  /* how many other pieces fall when this one goes */
/* bases: build.c */
void base_join(sim *s, u32 piece);                                           /* a new piece finds its base or founds one */
void base_end(sim *s, u32 base);                                             /* frees the slot of a base that has nothing left */
int build_settled(const sim *s, u32 base);                                   /* nothing of it is waiting for its stability or falling */
void build_forget(sim *s);                                                   /* drops what build.c keeps beside the state */
void rooms_forget(sim *s);
void rooms_changed(sim *s, u32 base);                                        /* walls, floors or doors of that base are others now. NONE32: anywhere */
void rooms_joined(sim *s, u32 to, u32 from);                                 /* two bases became one: the rooms of `from` are of `to` now */
int container_slot(sim *s);                                                  /* the lowest free container, marked as the search start. -1: full */
void base_leave(sim *s, u32 piece);                                          /* a piece is going away */
void bases_rebuild(sim *s);                                                  /* all from scratch: after loading an old save, on going online */
u32 base_at(const sim *s, vec3 pos);                                             /* the base whose ground that is, NONE32 for the wild */
int base_member(const sim *s, u32 base, u32 who);                            /* is it theirs or their crew's? Alone: did they build any of it */
/* The bases around pos, for claim_problem: those a piece there would join (out, up to max) and near: who holds one of at
 * least `least` pieces within two squares and is no friend of `person`, else NOBODY. Returns how many would be joined */
int base_claims(const sim *s, vec3 pos, u32 person, u32 least, u32 *out, int max, u32 *near);
void piece_pose(const piece *p, const piece_def *d, vec3 *pos, float *yaw);  /* where body and model go: differs from pos, yaw for door leaves (hinge, swing) */
void network_command(sim *s, u32 who, const sim_cmd *cmd);
void network_tick(sim *s);                                                   /* power, water, items, station heat, farm plots */
typedef struct net_info { float made, used, stored, capacity; int devices; } net_info;
int device_water_dirty(const sim *s, u32 device);                             /* stored water must be purified before drinking */
net_info network_info(const sim *s, u32 device, link_kind kind);
void rooms_tick(sim *s);
const room *room_at(const sim *s, vec3 pos);                                 /* 0 outdoors */
int is_sheltered(const sim *s, vec3 pos);                                    /* a roof overhead, whatever the sides are: life.sheltered asks for walls too */
int roof_above(const sim *s, vec3 pos, u32 ignore_body);
u32 sim_key(sim *s);                                                         /* derived_key, set on first use */

/* --- stamps.c --- */
/* The tick in which each thing last changed in a way that others can see: for whoever sends the world to clients. A stamp
 * is the value s->tick had after that tick, so whoever sent the world when s->tick was T sends next what has a stamp above T
 * (changes made between two ticks get the stamp of the tick that follows). A slot that was emptied has the stamp of the tick
 * in which it was. Taken once a tick in stamps.c from the things themselves, which also says what counts as showing:
 * pieces everything; devices what one sees from outside, not what their panel shows; containers their outside, and what is
 * in them only while somebody has them open; drops where and what; nodes whether they stand and how whole; creatures
 * where they are, where they look, what they do and their health; links all. Not saved: after loading everything is new. */
typedef enum stamp_kind { STAMP_PIECE, STAMP_DEVICE, STAMP_CONTAINER, STAMP_DROP, STAMP_NODE, STAMP_CREATURE, STAMP_LINK, STAMP_KINDS } stamp_kind;
typedef struct sim_stamps {
    u64 piece[MAX_PIECES], device[MAX_DEVICES], container[MAX_CONTAINERS], drop[MAX_DROPS], node[MAX_NODES], creature[MAX_CREATURES], link[MAX_LINKS];
    u64 newest[STAMP_KINDS];               /* the highest stamp of each kind: nothing above it, nothing to look for */
    int changed[STAMP_KINDS];              /* how many of each kind got a stamp in the last tick */
} sim_stamps;
const sim_stamps *sim_stamps_on(sim *s);   /* from now on, at the end of every tick; everything there is counts as changed now */
void stamps_tick(sim *s);
void stamps_all(sim *s);                   /* everything may be something else: after loading */
void stamps_forget(sim *s);

/* --- near.c --- */
/* Slots of the creatures or drops that may be within `radius` (16 m at most) of pos on the ground plan, in rising order;
 * the caller looks at each. -1: too many or too far for this, look at all of them instead */
int near_creatures(sim *s, vec3 pos, float radius, u16 *out, int max);
int near_drops(sim *s, vec3 pos, float radius, u16 *out, int max);
void near_drop(sim *s, u32 slot);                                            /* a drop took this slot */
void near_changed(sim *s);                                                   /* creatures or drops took slots or were moved */
void near_forget(sim *s);

/* --- nodes.c --- */
void nodes_tick(sim *s);
void node_add_body(sim *s, u32 node);                                        /* tree or stump, for sim_rebuild */
int node_lean_boxes(sim *s, box *out, int first);                              /* the boxes of those that lean, for sim_rebuild. With out 0 it only counts */
int node_soft_hit(const sim *s, vec3 origin, vec3 dir, float max_t, float *t); /* plants, which have no boxes. -1 when none */
int node_branches(const sim *s, u32 node);                                   /* are there sticks to break off by hand? */
void nodes_cover(sim *s, u32 piece);                                         /* a piece was placed: what lay there is gone */
void nodes_cover_all(sim *s);
int node_pick(sim *s, u32 who, u32 node);                                    /* pickup nodes by hand. 1 when taken */
void node_hit(sim *s, u32 who, u32 node, const item_stats *tool, vec3 at);   /* yields to that player's bag. NOBODY: turrets and blasts, yields nothing */

/* --- combat.c, creatures.c --- */
void combat_tick(sim *s);                                                    /* projectiles, fire, turrets, traps */
void weapon_tick(sim *s, u32 who, const sim_input *in);                      /* that player's attacks and reloading */
void combat_command(sim *s, u32 who, const sim_cmd *cmd);
/* For the prompt, changes nothing: what a blow of that player would meet now, BODY_NONE when it is out of reach, and with what
 * tool. 0: what they hold strikes no blows */
int blow_look(const sim *s, u32 who, item_stats *tool, sim_target *meets);
void creature_damage(sim *s, u32 creature, float amount, damage_type type, vec3 from, u32 by);   /* by: the player, or NOBODY */
void explosion(sim *s, vec3 pos, float radius, float damage, u32 by);
void creatures_tick(sim *s);                                                 /* spawning, AI, raids */
int creature_spawn(sim *s, int def, vec3 pos, int raid);                     /* index or -1 */
void raid_start(sim *s, u32 who, float strength);                            /* on the base that player built or stands at */
int sim_shot_step(sim *s, u32 index);                                       /* one tick of flight more for what is shot, not thrown or launched. 0: over, or no such thing */
projectile *projectile_launch(sim *s, const projectile *p);                   /* 0 when all are in flight */
float shield_absorb(sim *s, vec3 pos, float amount);                         /* hostile damage at pos, returns what gets through */
void noise_at(sim *s, vec3 pos, float loudness);                             /* metres it carries */
/* The same from somebody known: a player, BY_PERSON | person, or NOBODY for the place itself. A base gets known for the
 * noise of its own people and machines only: nobody calls raiders onto another's roof with a drum or a grenade */
void noise_by(sim *s, vec3 pos, float loudness, u32 by);

/* --- save.c --- */
int sim_save(const sim *s, const char *path);                                /* temp file, fsync, rename. 0 ok */
int sim_load(sim *s, const char *path, char *error, size_t error_size);      /* into a sim created with the save's seed, map and gen. Damaged files are refused */
int save_peek(const char *path, u64 *seed, world_map *map, int *gen, double *time);    /* each may be 0. Saves of before there were maps are MAP_REGION, those of before there were gens 0 */
