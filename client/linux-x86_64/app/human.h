/* A person as others see him: body, clothes, held thing. Any number of them, driven by plain state. */
#pragma once
#include "app/held.h"

/* A player's look, drawn from their key. Models: char_<man|woman>_<face>_<skin>, hair_<man|woman>_<hair>; gear for her is wear_<name>_w. */
enum { LOOK_FACES = 4, LOOK_SKINS = 3, LOOK_HAIRS = 6, LOOK_HAIR_TINTS = 6, LOOK_EYES = 4, LOOK_SHIRTS = 8 };
typedef struct look_parts { u8 woman, face, skin, hair, hair_tint, eyes, shirt; } look_parts;
static inline look_parts look_of(u32 look) {
    return (look_parts){ look & 1, (u8)((look >> 1) % LOOK_FACES), (u8)((look >> 4) % LOOK_SKINS), (u8)((look >> 8) % LOOK_HAIRS),
                         (u8)((look >> 12) % LOOK_HAIR_TINTS), (u8)((look >> 16) % LOOK_EYES), (u8)((look >> 20) % LOOK_SHIRTS) };
}

typedef struct human_state {
    vec3 pos, vel;                                          /* feet, m/s */
    float yaw, pitch;                                       /* where he looks */
    float hp;                                               /* losses make him flinch */
    u16 held, worn[WEAR_COUNT];                             /* item indices or NONE16 */
    u8 airborne, crouching, swinging, aiming, shooting, dead;
    float draw;                                             /* 0..1, bows and throws */
    u8 empty;                                               /* nothing is loaded */
    u32 look;                                               /* see look_of */
    u8 sprinting, in_water, asleep;
    u8 doing, doing_arg; float doing_time;                  /* doing_kind, e.g. which emote, seconds since it began */
    u8 hits, hit_from;                                      /* counts up with every blow taken; where the last came from: 0 front, 1 right, 2 back, 3 left */
    float talk;                                             /* seconds a chat line of theirs still shows */
} human_state;

typedef struct human {
    rig body, jeans, worn[WEAR_COUNT];
    rig held; thing thing; xform inside, held_at; float size;
    u16 held_item, worn_item[WEAR_COUNT];
    int shown, fresh;                                       /* all zero = nobody. fresh: something on him has no pose yet */
    gait_ease ease;
    /* Eased: the drawn string, the hand at it, seconds at full draw, since the shot, until the next arrow is on the string */
    float waited;                                           /* since the last pose */
    float draw, pulled, full, fired, fetch, cocked, whirl, spin;
    float swing; int was_swinging, was_shooting;
    float natural, placed, second;                          /* shares: held as the hand hangs, at a place of its own, by the other hand */
    float skirt[4][2], skirt_v[4][2], splay[2];              /* the coat's panels */
    vec3 tip; int tip_shown;                                /* the business end of what he holds, in the world: flame, muzzle */
} human;

/* Whether a crowd's member needs a new pose this frame: always up close, every few frames far away or out of sight.
 * dist: metres as he looks, less through a scope. who spreads them over the frames. */
int human_due(const human *h, float dist, u32 who, u32 frame);
/* Shows him this frame. pose 0 keeps the last pose, see human_due. */
void human_show(human *h, const content *c, const human_state *st, float dt, int pose);
void human_free(human *h);

/* Wearables are modelled where they sit on the body. This is their middle, at part `up` of their height. */
vec3 worn_middle(const vis *v, float up);
