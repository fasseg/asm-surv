/* A person as others see him: body, clothes, held thing. Any number of them, driven by plain state. */
#pragma once
#include "app/held.h"

typedef struct human_state {
    vec3 pos, vel;                                          /* feet, m/s */
    float yaw, pitch;                                       /* where he looks */
    float hp;                                               /* losses make him flinch */
    u16 held, worn[WEAR_COUNT];                             /* item indices or NONE16 */
    u8 airborne, crouching, swinging, aiming, shooting, dead;
    float draw;                                             /* 0..1, bows and throws */
    u8 empty;                                               /* nothing is loaded */
} human_state;

typedef struct human {
    rig body, jeans, worn[WEAR_COUNT];
    rig held; thing thing; xform inside, held_at; float size;
    u16 held_item, worn_item[WEAR_COUNT];
    int shown;                                              /* all zero = nobody */
    gait_ease ease;
    /* Eased: the drawn string, the hand at it, seconds at full draw, since the shot, until the next arrow is on the string */
    float draw, pulled, full, fired, fetch, cocked, whirl, spin;
    float swing; int was_swinging, was_shooting;
    float natural, placed, second;                          /* shares: held as the hand hangs, at a place of its own, by the other hand */
    float skirt[4][2], skirt_v[4][2], splay[2];              /* the coat's panels */
} human;

/* Shows him this xform. pose 0 keeps the last pose, for those far away. */
void human_show(human *h, const content *c, const human_state *st, float dt, int pose);
void human_free(human *h);

/* Wearables are modelled where they sit on the body. This is their middle, at part `up` of their height. */
vec3 worn_middle(const vis *v, float up);
