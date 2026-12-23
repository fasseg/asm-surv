/* Footsteps. Whoever has a body on this screen is heard when a foot of it comes down, not when the simulation says so. */
#pragma once
#include "app/visual.h"

/* One walker this frame. r: the body that is shown, its gait already moved on */
typedef struct step_body {
    const rig *r;
    vec3 feet;
    float yaw;
    u32 who;                                                /* the same person always sounds the same */
    u8 grounded, crouching, still;                          /* still: dead, lying, sitting */
} step_body;

void steps_reset(void);
/* The player himself. shown: his body from outside, 0 = first person, where his gait goes on unseen. walks: see human.h, to a seat or a bed and back */
void steps_own(const sim *s, const rig *shown, vec3 feet, float yaw, int walks, float dt);
float steps_own_bob(void);                                  /* a phase whose sine is lowest when his weight is on a foot, 2 pi a step */
void steps_player(const sim *s, u32 who, const step_body *b, float dt);
void steps_creature(const sim *s, u32 index, const step_body *b, float dt);
void steps_unseen(const sim *s, u32 who, vec3 feet, float carries);   /* the simulation's step, for somebody without a body here */
void steps_jump(const sim *s, u32 who, vec3 feet);
void steps_land(const sim *s, u32 who, vec3 feet, float fall);   /* fall: m/s */
const char *steps_struck(const sim *s, vec3 at, u32 index, u16 kind);   /* the sound of a blow or a bullet on the ground or on a prop */
