/* How each thing is held and how its own parts move, the same in first and third person. */
#pragma once
#include "app/visual.h"
#include "app/xform.h"

typedef enum style { HOLD_NOTHING, HOLD_CARRY, HOLD_STICK, HOLD_HAFT, HOLD_HEAVY, HOLD_BLADE, HOLD_KNIFE, HOLD_SPEAR, HOLD_TORCH, HOLD_LAMP, HOLD_POWER, HOLD_PISTOL,
                     HOLD_LONG, HOLD_HIP, HOLD_BOW, HOLD_THROW, HOLD_COUNT } style;
typedef struct place { vec3 p, r; } place;                  /* metres and degrees (pitch, yaw, roll) */
static inline xform place_frame(place a) { return (xform){ a.p, degrees(a.r.x, a.r.y, a.r.z) }; }
static inline place mix_place(place a, place b, float t) { return (place){ v3_lerp(a.p, b.p, t), v3_lerp(a.r, b.r, t) }; }
static inline place add_place(place a, place b, float t) { return (place){ v3_mad(a.p, b.p, t), v3_mad(a.r, b.r, t) }; }

typedef enum reload_kind { RELOAD_MAGAZINE, RELOAD_ROUNDS, RELOAD_BREECH } reload_kind;
/* Models that need more than their style. Points are in the item's space. */
typedef struct thing {
    const char *model; style style;
    const char *left; vec3 left_at, left_turn;              /* where and how the second hand holds it */
    float sight;                                            /* height of the line of sight above the grip, 0 = as it is */
    float out;                                              /* aiming: how far the grip is before the eye, 0 = as usual. The stock passes below it */
    float above, front;                                     /* aiming: the eye is so far above the sights, the one this far before the grip stays in the middle */
    float low;                                              /* aiming: a hand on top of the stock goes down out of the picture */
    float kick;                                             /* recoil, 1 = a rifle */
    reload_kind reload; vec3 port;                          /* where the second hand puts the ammunition */
    float travel;                                           /* of the bolt or slide, metres */
    const char *right;                                      /* instead of the style's */
    place rest;                                             /* added to the style's */
    float turn;                                             /* then turned about its own upright axis, first person only */
    vec3 tip, nock; float bend;                             /* the string's end and middle, how far the limbs go (radians) */
} thing;

typedef struct style_places { place rest, run, back, hit, after; const char *right; place aside; } style_places;
extern const style_places styles[HOLD_COUNT];

/* What a pak model is, how it sits in the grip and how much smaller things without a grip are drawn. */
thing held_find(int model, xform *inside, float *size);
/* The same as others see it, nearer to its own size. deep: half its depth if it lies on both hands, else 0 */
thing held_outside(int model, xform *inside, float *size, float *deep);
/* A blow or throw t seconds after it began: slow draw back, fast strike that is fastest at the hit, long follow through */
place held_blow(style of, float t, float contact, float period, int thrown);

typedef struct held_state {
    float draw, fired;                                      /* 0..1; seconds since the last shot */
    int arrow;                                              /* something lies on the string */
    float cocked;                                           /* crossbow: 1 the string is on the nut */
    vec3 mag; int no_mag;                                   /* where the magazine is on its way */
    float bolt, drum;                                       /* 0..1 back; the cylinder's angle */
    float whirl; vec3 down;                                 /* sling: angle; where it hangs in the item's space */
} held_state;
#define DRAW_LENGTH 0.42f
/* The moving parts of a model with the held skeleton */
void held_pose(const thing *k, int model, const held_state *st, bone_pose *local);
float held_tremble(float held);                             /* 0..1 after holding a full draw for some seconds */

/* Two bones from `shoulder` to `hand`, the joint towards `out`. bones: at rest; q: model space turns from the rest pose */
void limb_bend(vec3 upper, vec3 lower, vec3 shoulder, vec3 hand, vec3 out, vec3 *joint, vec3 *end, quat q[2]);
/* The hand's turn about the lower bone, which the forearm takes part in */
float limb_twist(vec3 lower, quat q, quat hand);
