/* A person as others see him: body, clothes, held thing. Any number of them, driven by plain state. */
#pragma once
#include "app/visual.h"

typedef struct human_state {
    vec3 pos, vel;                                          /* feet, m/s */
    float yaw, pitch;                                       /* where he looks */
    float hp;                                               /* losses make him flinch */
    u16 held, worn[WEAR_COUNT];                             /* item indices or NONE16 */
    u8 airborne, crouching, swinging, aiming, shooting, dead;
} human_state;

typedef struct human {
    rig body, worn[WEAR_COUNT];
    vis held;
    u16 held_item, worn_item[WEAR_COUNT];
    int shown;                                              /* all zero = nobody */
    gait_ease ease;
} human;

/* Shows him this frame. pose 0 keeps the last pose, for those far away. */
void human_show(human *h, const content *c, const human_state *st, float dt, int pose);
void human_free(human *h);

/* Wearables are modelled where they sit on the body. This is their middle, at part `up` of their height. */
vec3 worn_middle(const vis *v, float up);
/* Where a held model goes for its grip to be at `grip` */
vec3 in_hand(const vis *held, vec3 grip, quat q, const item_def *d, float scale);
