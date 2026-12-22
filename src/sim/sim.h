/* The whole game state and its rules. No engine, audio or UI calls. Deterministic:
 * the same content, seed and commands give the same state on every run. */
#pragma once
#include "sim/content.h"

#define SIM_HZ 60
#define SIM_DT (1.0f / SIM_HZ)
#define SLEEP_RATE 40.0f                  /* day time and body run this much faster while life.sleeping */
enum { BAG_SLOTS = 40, HOTBAR = 8, MAX_PIECES = 8192, MAX_DEVICES = 2048, MAX_LINKS = 4096, MAX_CONTAINERS = 1536, CONTAINER_SLOTS = 32,
       MAX_CREATURES = 128, MAX_DROPS = 512, MAX_PROJECTILES = 256, MAX_EVENTS = 512, QUEUE_LEN = 6, MAX_ROOMS = 256, STACK_PARTS = 5 };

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

typedef struct player {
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
    /* Hand crafting queue */
    struct { u16 recipe, count; item_stack inputs[6]; float progress; } craft[QUEUE_LEN];
    float carry_weight, carry_max;
    float fall_speed;
} player;
#define NONE32 0xffffffffu

typedef struct piece {
    u16 def; u8 used, open, on, room_sides; /* def NONE16 = free slot */
    u16 device;                            /* index into devices or NONE16 */
    vec3 pos; float yaw;
    float hp, stability;                   /* stability 0..1 */
    u32 body;                              /* physics body, not saved */
} piece;

typedef struct device {
    u8 used, kind, active, starved;
    u32 piece;
    u16 container, power_net, water_net, filter;  /* filter: sorter item */
    float stored, water_stored;            /* Wh and litres */
    float temperature, fuel;               /* fuel: seconds left */
    float satisfied;                       /* 0..1 share of demanded power received */
    struct { u16 recipe, count; item_stack inputs[6]; } queue[QUEUE_LEN];
    float progress, timer, aim_yaw, aim_pitch;
    u32 target;                            /* turret: creature index */
} device;

typedef enum link_kind { LINK_POWER, LINK_WATER, LINK_ITEM } link_kind;
typedef struct link { u8 used, kind; u16 a, b; } link;         /* device indices. Items flow a -> b */

typedef struct container { u8 used, slots, looted, kind; u32 owner; item_stack slot[CONTAINER_SLOTS]; vec3 pos; u32 body; } container;
/* kind 0 piece, 1 world loot, 2 corpse: owner is a creature, or NONE32 for the player's, which alone uses pos (saved) and body (not saved).
 * BODY_LOOT owner = container index */

typedef struct node_state { float hp; float respawn; u32 body; u8 gone; } node_state;   /* parallel to layout.nodes */

typedef enum creature_mode { CM_IDLE, CM_WANDER, CM_ALERT, CM_CHASE, CM_ATTACK, CM_FLEE, CM_SEARCH, CM_RAID, CM_DEAD } creature_mode;
typedef struct creature {
    u8 used, mode, raid, anim;             /* anim: 0 idle 1 walk 2 run 3 attack 4 hit 5 die */
    u16 def, group;
    capsule_state body; float yaw, target_yaw;
    float hp, timer, attack_timer, anim_time, stun, burn;
    vec3 goal, home;
    u32 target_piece, body_id;
} creature;

typedef struct drop { u8 used; item_stack stack; vec3 pos, vel; float age; } drop;
/* PROJ_FIRE is a burning patch and PROJ_MINE a mine, both lie still. from_player: 0 creature, 1 player, 2 turret */
typedef enum projectile_kind { PROJ_ARROW, PROJ_BULLET, PROJ_SPEAR, PROJ_GRENADE, PROJ_ROCKET, PROJ_FLAME, PROJ_PLASMA, PROJ_MOLOTOV, PROJ_MINE, PROJ_FIRE } projectile_kind;
typedef struct projectile { u8 used, from_player, damage_type, kind; vec3 pos, vel; float damage, penetration, blast, life, gravity; u16 item, pad;
                            item_stack thrown; /* a thrown weapon itself, to pick up again */ } projectile;
typedef struct room { u8 used, airtight, heated; u16 cells; vec3 min, max; float temperature, clean; } room;

/* What just happened, for sound, particles, messages and statistics. Cleared at the start of each tick. */
typedef enum event_kind {
    EV_NONE, EV_MESSAGE /* text */, EV_PICKUP, EV_CRAFTED, EV_CRAFT_FAILED, EV_RESEARCHED, EV_SKILL_UP, EV_ITEM_BROKE,
    EV_SWING, EV_HIT_NODE, EV_NODE_GONE, EV_HIT_CREATURE, EV_HIT_PIECE, EV_HIT_GROUND, EV_CREATURE_DIED, EV_CREATURE_CALL, EV_CREATURE_ATTACK,
    EV_SHOT, EV_DRY_FIRE, EV_RELOAD, EV_BEAM /* pos -> pos2 */, EV_EXPLOSION, EV_PLAYER_HURT, EV_PLAYER_DIED, EV_FOOTSTEP, EV_JUMP, EV_LAND, EV_SPLASH,
    EV_PIECE_PLACED, EV_PIECE_REMOVED, EV_PIECE_COLLAPSED, EV_PIECE_UPGRADED, EV_DOOR, EV_SWITCH, EV_LINKED, EV_EAT, EV_DRINK, EV_HEAL, EV_EQUIP,
    EV_RAID_START, EV_RAID_END, EV_WEATHER, EV_OBJECTIVE, EV_GAME_WON, EV_COUNT } event_kind;
typedef struct sim_event { u16 kind, id; u32 index; vec3 pos, pos2; float value; char text[64]; } sim_event;

typedef enum cmd_kind {
    CMD_NONE,
    /* bag slots: 0..BAG_SLOTS-1 bag, 100+n worn, 200+n slot of the open container */
    CMD_MOVE_STACK /* a from, b to, n count (0 all) */, CMD_DROP_STACK /* a slot, n */, CMD_USE_ITEM /* a slot */, CMD_SELECT_HOTBAR /* a */,
    CMD_QUICK_MOVE /* a slot: bag <-> open container or worn */, CMD_SORT_BAG,
    CMD_CRAFT /* a recipe, n count, b device or NONE32 for hand; slots[] optional bag slot per input */, CMD_CRAFT_CANCEL /* a queue index, b device */,
    CMD_ATTACH_PART /* a weapon slot, b part slot in bag */, CMD_DETACH_PART /* a weapon slot, b index in parts */,
    CMD_REPAIR /* a slot */, CMD_DISMANTLE /* a slot */, CMD_RESEARCH /* a research */,
    CMD_BUILD /* a piece def, pos, yaw */, CMD_UPGRADE_PIECE /* a piece */, CMD_REPAIR_PIECE /* a */, CMD_REMOVE_PIECE /* a */,
    CMD_USE_PIECE /* a: door, bed, open container or station */, CMD_CLOSE, CMD_TOGGLE_DEVICE /* a device */,
    CMD_LINK /* a, b devices, n link_kind */, CMD_UNLINK /* a device */, CMD_SET_FILTER /* a device, b item */,
    CMD_INTERACT /* whatever sim_target points at */, CMD_RELOAD, CMD_RESPAWN, CMD_SLEEP } cmd_kind;
typedef struct sim_cmd { u16 kind; u32 a, b, n; vec3 pos; float yaw; u16 slots[6]; } sim_cmd;

/* Held controls, sampled once per tick */
typedef struct sim_input { float move_x, move_z; float yaw, pitch; u8 jump, sprint, crouch, attack, aim; } sim_input;

typedef struct sim_cheats { u8 god, noclip, build_free, craft_free, no_ai, no_weather, pad[2]; } sim_cheats;

typedef struct sim_target { body_kind kind; u32 index; vec3 pos, normal; float distance; } sim_target;

typedef struct sim_stats { u32 kills, crafted, built, harvested, deaths, raids_survived; float distance; } sim_stats;

typedef struct sim {
    /* Set by sim_create, not part of the save */
    const content *c;
    terrain *ground;
    world_layout *layout;
    phys *phys;
    sim_event events[MAX_EVENTS]; int event_count;
    sim_target target;                     /* what the player looks at, updated every tick */
    int structure_dirty, network_dirty, rooms_dirty;
    u32 derived_key;                       /* names this sim in the static caches of network.c and rooms.c, 0 until used */
    /* Saved */
    u64 seed, tick;
    double time;                           /* seconds of game time since day 0 midnight */
    rng rng;
    weather weather;
    player player;
    u32 open_container, open_device;       /* NONE32 when closed */
    u8 known[MAX_RESEARCH];                /* 1 researched, 2 blueprint found */
    u8 studied[MAX_ITEMS];                 /* dismantled before */
    u32 insight;                           /* research points */
    u8 climate_stage;                      /* 0..5 repairs done, 5 wins the game */
    float raid_heat, raid_timer; u8 raid_active;
    sim_cheats cheats;
    sim_stats stats;
    piece pieces[MAX_PIECES]; int piece_top;     /* one past the highest used slot */
    device devices[MAX_DEVICES]; int device_top;
    link links[MAX_LINKS]; int link_top;
    container containers[MAX_CONTAINERS]; int container_top; /* the first layout.loot_count belong to the world's loot spawns */
    node_state nodes[MAX_NODES];
    creature creatures[MAX_CREATURES];
    drop drops[MAX_DROPS];
    projectile projectiles[MAX_PROJECTILES];
    room rooms[MAX_ROOMS]; int room_count;
} sim;

/* --- sim.c --- */
sim *sim_create(const content *c, u64 seed);               /* generates the world and a new game */
sim *sim_create_on(const content *c, u64 seed, terrain *t);/* same with a ready terrain, takes ownership */
void sim_destroy(sim *s);
void sim_tick(sim *s, const sim_input *in, const sim_cmd *cmds, int cmd_count);
u64 sim_hash(const sim *s);                                /* of the saved state */
sim_event *sim_emit(sim *s, event_kind kind, vec3 pos, u32 index, u16 id, float value); /* never null */
void sim_message(sim *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void sim_rebuild(sim *s);                                  /* after loading: physics bodies, networks, rooms */

/* --- items.c: stacks and containers --- */
item_stack stack_make(const content *c, int item, int count, int quality);   /* full durability, item's own material */
void stack_stats(const content *c, const item_stack *s, item_stats *out);    /* material, quality and parts applied */
int stack_same(const item_stack *a, const item_stack *b);                    /* may merge */
int slots_add(const content *c, item_stack *slots, int n, item_stack *in);   /* moves what fits, returns what is left */
int slots_count(const item_stack *slots, int n, int item);
int slots_take(item_stack *slots, int n, int item, int count);               /* returns taken */
item_stack *slot_ptr(sim *s, u32 slot);                                      /* CMD_* slot numbering, 0 when invalid */
int player_give(sim *s, item_stack st);                                      /* drops the rest at the feet, returns count kept */
void drop_spawn(sim *s, item_stack st, vec3 pos, vec3 vel);
void items_command(sim *s, const sim_cmd *cmd);
void items_tick(sim *s);                                                     /* drops, carried weight, spoilage */

/* --- craft.c, research.c --- */
int recipe_known(const sim *s, int recipe);
int ingredient_matches(const content *c, const ingredient *g, const item_stack *st);
int recipe_can(const sim *s, int recipe, u32 device, const char **why);      /* why: short reason, static text */
int recipe_preview(const sim *s, int recipe, const u16 slots[6], u32 device, item_stack *out); /* what crafting now would give */
void craft_command(sim *s, const sim_cmd *cmd);
void craft_tick(sim *s);                                                     /* hand queue and station queues */
int research_can(const sim *s, int research, const char **why);
void research_command(sim *s, const sim_cmd *cmd);
void skill_gain(sim *s, skill_kind k, float amount);
int research_learn(sim *s, u32 slot);                                        /* uses up a blueprint */

/* --- survival.c --- */
void survival_tick(sim *s);
void player_damage(sim *s, float amount, damage_type type, vec3 from);       /* armour applied */
void player_respawn(sim *s);
int consume_item(sim *s, u32 slot);
void player_hurt(sim *s, float amount, vec3 from);                           /* ignores armour: falls, hunger, poison */

/* --- player.c: movement, aiming, target --- */
void player_tick(sim *s, const sim_input *in);
vec3 player_eye(const sim *s);
void player_command(sim *s, const sim_cmd *cmd);                             /* interact, use piece, close, sleep */
void player_drop_corpse(sim *s);                                             /* bag, worn items and queued inputs into corpse containers */

/* --- build.c, network.c, rooms.c --- */
typedef struct placement { vec3 pos; float yaw; int ok; const char *why; float stability; } placement;
void build_snap(const sim *s, int piece_def_index, vec3 aim_origin, vec3 aim_dir, float yaw, placement *out); /* for the ghost preview, and re-checked by CMD_BUILD */
void build_command(sim *s, const sim_cmd *cmd);
void build_tick(sim *s);                                                     /* stability, collapse, weather wear, doors */
void piece_damage(sim *s, u32 piece, float amount, damage_type type);
void piece_destroy(sim *s, u32 piece, int salvage);
void piece_pose(const piece *p, const piece_def *d, vec3 *pos, float *yaw);  /* where body and model go: differs from pos, yaw for door leaves (hinge, swing) */
void network_command(sim *s, const sim_cmd *cmd);
void network_tick(sim *s);                                                   /* power, water, items, station heat, farm plots */
typedef struct net_info { float made, used, stored, capacity; int devices; } net_info;
int device_water_dirty(const sim *s, u32 device);                             /* stored water must be purified before drinking */
net_info network_info(const sim *s, u32 device, link_kind kind);
void rooms_tick(sim *s);
const room *room_at(const sim *s, vec3 pos);                                 /* 0 outdoors */
int is_sheltered(const sim *s, vec3 pos);                                    /* solid roof overhead */
int roof_above(const sim *s, vec3 pos, u32 ignore_body);
u32 sim_key(sim *s);                                                         /* derived_key, set on first use */

/* --- nodes.c --- */
void nodes_tick(sim *s);
void node_add_body(sim *s, u32 node);                                        /* tree or stump, for sim_rebuild */
int node_soft_hit(const sim *s, vec3 origin, vec3 dir, float max_t, float *t); /* plants, which have no boxes. -1 when none */
int node_pick(sim *s, u32 node);                                             /* pickup nodes by hand. 1 when taken */
void node_hit(sim *s, u32 node, const item_stats *tool, vec3 at);            /* yields to the bag */

/* --- combat.c, creatures.c --- */
void combat_tick(sim *s, const sim_input *in);                               /* attacks, reload, projectiles */
void combat_command(sim *s, const sim_cmd *cmd);
void creature_damage(sim *s, u32 creature, float amount, damage_type type, vec3 from, int by_player);
void explosion(sim *s, vec3 pos, float radius, float damage, int by_player);
void creatures_tick(sim *s);                                                 /* spawning, AI, raids */
int creature_spawn(sim *s, int def, vec3 pos, int raid);                     /* index or -1 */
void raid_start(sim *s, float strength);
projectile *projectile_launch(sim *s, const projectile *p);                   /* 0 when all are in flight */
float shield_absorb(sim *s, vec3 pos, float amount);                         /* hostile damage at pos, returns what gets through */
void noise_at(sim *s, vec3 pos, float loudness);                             /* metres it carries */

/* --- save.c --- */
int sim_save(const sim *s, const char *path);                                /* temp file, fsync, rename. 0 ok */
int sim_load(sim *s, const char *path, char *error, size_t error_size);      /* into a sim created with the save's seed. Damaged files are refused */
int save_peek(const char *path, u64 *seed, double *time);
