/* Game level cheat protection for the server. It only judges what the server sees anyway, nothing runs on or reads from
 * the player's machine. Prevention lives where the rules are (sim: every command is checked, net: only send what is near);
 * this module limits time and rates, watches for what remains, and collects evidence into cases. See docs/cheating.md.
 * No engine, simulation or network dependency: the server feeds it plain observations. One thread. */
#pragma once
#include "core/base.h"
#include <stdio.h>

#define GUARD_SLOTS 128
#define GUARD_RECORDS 4096      /* players remembered across sessions */
#define GUARD_KEY 32
#define GUARD_HZ 60
#define GUARD_NOTICES 64
#define GUARD_REWIND_MS 250

typedef enum evidence {
    EVI_IMPOSSIBLE,     /* a command no unmodified client can send, whatever the delay */
    EVI_MALFORMED,      /* authenticated but undecodable */
    EVI_CLOCK,          /* more game time asked for than has passed */
    EVI_FLOOD,          /* commands far above what hands can do */
    EVI_LAG_SWITCH,     /* silence, then hits out of the backlog, again and again */
    EVI_SNAP,           /* view jumps exactly onto targets and stops dead */
    EVI_REACTION,       /* hits sooner after a target appears than nerves allow */
    EVI_WALL_TRACK,     /* view follows somebody it cannot see */
    EVI_DECOY,          /* view follows something that is not there */
    EVI_COUNT
} evidence;

typedef enum verdict { VERDICT_CLEAR, VERDICT_SUSPECT, VERDICT_CASE, VERDICT_PROVEN } verdict;
typedef enum guard_role { ROLE_PLAYER, ROLE_ADMIN, ROLE_WARDEN } guard_role;    /* wardens: the owner's agents that go after cases */
typedef enum rate_class { RATE_ACT, RATE_BAG, RATE_BUILD, RATE_CHAT, RATE_SHOW, RATE_COUNT } rate_class;

typedef struct guard_rules {
    u8 watch;           /* collect evidence at all */
    u8 decoys;          /* show suspects things that are not there */
    u8 kick_proven;     /* the only automatic punishment. Statistics alone never punish */
} guard_rules;

typedef struct guard_record {
    u8 key[GUARD_KEY]; u32 id;          /* id names the player in cases, never reused */
    float score[EVI_COUNT]; u32 count[EVI_COUNT];
    double seen;                        /* guard time of the last decay */
    u8 used, verdict, cleared, pad[5];  /* cleared: an admin looked and found nothing, soft evidence counts half */
} guard_record;

/* What one player's view did this tick, relative to the target closest to the crosshair */
typedef struct aim_view {
    float yaw, pitch;
    vec3 eye, target;                   /* as this player saw them, after rewinding */
    float radius;                       /* of the target, metres */
    u32 target_id;                      /* 0: nothing near the crosshair */
    u8 visible;                         /* line of sight on the server */
    u8 known;                           /* crew marker, name tag or similar shows it anyway */
    u8 fired, hit;                      /* a shot this tick, and whether it hit target_id */
} aim_view;

typedef struct guard_notice { u32 id; u8 slot, verdict, before, pad; } guard_notice;
typedef struct guard guard;

/* True when the straight line is free. Used to keep decoys out of sight. */
typedef int (*guard_sight)(void *user, vec3 from, vec3 to);

guard *guard_create(u64 secret, guard_rules rules);     /* secret: random, must not be derived from the world seed */
void guard_destroy(guard *g);
void guard_set_rules(guard *g, guard_rules rules);
void guard_tick(guard *g);                              /* once per simulation tick, before the inputs */

void guard_join(guard *g, u32 slot, const u8 key[GUARD_KEY], guard_role role);
void guard_leave(guard *g, u32 slot);

/* --- limits: these prevent, whether or not anybody is watching --- */
int guard_take_inputs(guard *g, u32 slot, int wanted);  /* how many input ticks may be simulated now */
int guard_take_command(guard *g, u32 slot, rate_class k);
float guard_wait(const guard *g, u32 slot, rate_class k);  /* seconds until one more of that class is taken */
/* How far back a shot may look: what the client claims, but never more than the delay the server measured itself */
float guard_rewind_ms(float claimed_ms, float rtt_ms, float jitter_ms, float interpolation_ms);

/* --- observations --- */
void guard_report(guard *g, u32 slot, evidence kind, float times);
void guard_aim(guard *g, u32 slot, const aim_view *v);
void guard_gap(guard *g, u32 slot, float gap_ms, int hits_in_backlog);

/* --- decoys: creatures or people that only this client is told about, always out of its sight --- */
typedef struct guard_decoy { u8 active, look; vec3 pos; float yaw; } guard_decoy;       /* look: random, choose a model by it */
const guard_decoy *guard_decoy_of(const guard *g, u32 slot);
void guard_decoy_tick(guard *g, u32 slot, vec3 eye, guard_sight sight, void *user);

/* --- cases --- */
verdict guard_verdict(const guard *g, u32 slot);
int guard_must_kick(const guard *g, u32 slot);
int guard_poll(guard *g, guard_notice *out);            /* changed verdicts, for the log, admins and wardens */
const guard_record *guard_find(const guard *g, u32 id);
int guard_list(const guard *g, verdict at_least, u32 *ids, int max);   /* the worst first. Returns how many */
void guard_clear(guard *g, u32 id);                     /* an admin says: innocent */
float guard_score(const guard_record *r);
const char *evidence_name(evidence kind);
/* One JSON object on one line. Holds numbers and fixed words only: names and chat are written by the accused, and whoever
 * reads the case may be a language model. */
int guard_case_json(const guard *g, u32 id, char *out, size_t size);
int guard_save(const guard *g, const char *path);
int guard_load(guard *g, const char *path);             /* 0 and unchanged if missing or damaged */
