/* Turns models into engine instances: a slot allocator, streaming of the static world, animated characters. */
#pragma once
#include "app/assets.h"
#include "sim/sim.h"

typedef struct vis { u32 base; u16 model, count; } vis;     /* count 0 = nothing. model is a pak model */
#define TINT_DEFAULT 0x80ffffffu
#define TINT_INDOOR 0x00ffffffu

void vis_init(void);
void vis_reset(void);                                       /* everything hidden and free */
vis vis_create(int pak_model, vec3 pos, quat rot, float scale, u32 tint);
vis vis_create_content(int content_model, vec3 pos, float yaw, float scale, u32 tint);
void vis_move(const vis *v, vec3 pos, quat rot, float scale);
void vis_tint(const vis *v, u32 tint);
void vis_tint_part(const vis *v, u32 part, u32 tint);
void vis_free(vis *v);
u32 vis_used(void);

/* Skinned models share a pool of private mesh copies per model */
void vis_pool_print(void);
void vis_pool_churn(int count, u32 seed);                  /* for measuring: unseen rigs that come and go */
/* What a body does beside its clip. Angles in radians, all of it eased by the caller. */
typedef struct rig_motion {
    float walk, run;                                        /* speeds the clips were made for, 0 = plain clips */
    float speed;                                            /* m/s, negative goes backwards */
    float heading;                                          /* legs turn this far from where the chest points */
    float look_yaw, look_pitch;                             /* head and neck */
    float bend;                                             /* chest into the curve */
    float aim;                                              /* chest and arms up or down */
    float arms;                                             /* both arms at the shoulders, on top of aim */
    float crouch;                                           /* 0..1, only for bodies with that clip */
    vec3 flinch;                                            /* jolt of the chest: pitch, yaw, roll */
    float fight;                                            /* 0..1 squared up to what it is about to strike */
    int armed;                                              /* it strikes with a gun: up while it is squared up, and at every shot */
    int flying;
    float fwd, right, spin;                                 /* from gait_follow: m/s ahead and to the right of where the body faces, rad/s of its turning */
} rig_motion;

/* Remembers what gait_follow eases */
typedef struct gait_ease { float speed, spin, yaw, hp, shock; int known; } gait_ease;
/* Derives speed, heading, bend and flinch from how a body moves. walk and run must be set. A falling hp makes it flinch. */
void gait_follow(rig_motion *m, gait_ease *e, vec3 vel, float yaw, float hp, float dt);

/* People (person.c): bodies with the bones and clips of a person go by their velocity, with steps to the side and
   backwards, and do things on top of that. All of it is asked for anew every frame. */
/* clip 0 = nothing. keep: arms an upper clip leaves alone, 1 left, 2 right. cut: it goes on where the one before left off,
   with the body put elsewhere for it, so nothing is faded */
typedef struct rig_part { const pak_clip *clip; float time; u8 keep, cut; } rig_part;
typedef struct rig_person {
    rig_part whole;                                         /* instead of going: lying, sitting, falling, dying */
    rig_part upper; float legs;                             /* on top, from the chest up; legs: how much of it the legs do too while standing */
    float talk, shut, brows;                                /* the face: 0..1 the jaw goes, 0..1 lids closed, degrees the brows are up */
    float eye_yaw, eye_pitch;                               /* radians from straight ahead */
    u8 feet, far;                                           /* feet follow the ground; far: the cheap way, no face, fewer clips */
    u8 holds;                                               /* something is in the hand: standing around, it does not go to the neck */
    u32 who;                                                /* picks variants, the same on every screen */
    /* kept between frames */
    rig_part wholes[2], uppers[2]; float whole_fade, upper_fade, legs_of[2];   /* now and what fades out */
    float fwd, right, back, side, heading, idle_time, blink;
    float ground[2], tip[2];                                /* under each foot: metres against where the body stands, slope */
    u32 blinks; u8 backing, begun, grounded;
    u8 wide;                                                /* wide eyes: the lids turn further to shut */
} rig_person;

typedef struct rig {
    vis v;
    int slot;                                               /* pool entry, -1 = rigid */
    u64 out;                                                /* parts left out, see rig_leave_out */
    int clip, last_clip; float time, last_time, fade;
    rig_motion motion; float phase;                         /* of the gait, shared by walk and run */
    bone_pose global[MAX_BONES_PER_RIG];                    /* model space, for held things */
    rig_person person;
} rig;
int rig_create(rig *r, int pak_model, u32 tint);            /* 0 ok */
void rig_free(rig *r);
/* Leaves parts out, one bit each, and gives their copies back. Whether one came back: it needs a pose before it shows. */
int rig_leave_out(rig *r, u64 parts);
/* Advances and poses. clip: index into rig_clips. time < 0 lets it run by itself.
   With motion.walk set, idle, walk and run are one blend by motion.speed whose feet keep up with the ground. */
enum { CLIP_IDLE, CLIP_WALK, CLIP_RUN, CLIP_ATTACK, CLIP_HIT, CLIP_DIE, CLIP_JUMP, CLIP_SWING, CLIP_AIM, CLIP_SHOOT, CLIP_CROUCH, CLIP_COUNT };
void rig_update(rig *r, int clip, float time, float dt, vec3 pos, quat rot, float scale, int pose);
/* The same in two steps: whoever wants to change `global` does it in between. rig_step returns whether there is a new pose. */
int rig_step(rig *r, int clip, float time, float dt, int pose);
void rig_show(rig *r, vec3 pos, quat rot, float scale, int posed);
void rig_apply(rig *r, const bone_pose *local, vec3 pos, quat rot, float scale);   /* a pose made by the caller */
/* Clothes. pose 0 only moves them, for when the leader kept its pose too. Right after the leader they share its bones. */
void rig_follow(rig *r, const rig *leader, vec3 pos, quat rot, float scale, int pose);
/* Bones the leader lacks keep to their parent, turned by `turns` in its space (one per own bone, 0 = none) */
void rig_follow_turned(rig *r, const rig *leader, const quat *turns, vec3 pos, quat rot, float scale);
/* People. rig_step with clip -1 poses what `person` asks for; with a clip of the list a creature's doings are
   turned into that. rig_ground puts the feet of a fresh pose on what is under them (rig_update does it itself). */
int rig_is_person(const rig *r);
const pak_clip *rig_clip(const rig *r, const char *name);   /* 0 when the body has none */
int person_step(rig *r, int skeleton, int clip, float time, float dt, int pose);
void person_near(rig *r, int clip, vec3 pos);
void rig_ground(rig *r, vec3 pos, quat rot, float scale, float dt);
int rig_bone(const rig *r, const char *name, vec3 pos, quat rot, float scale, vec3 *out_pos, quat *out_rot); /* world space */

/* Props, nature and loot around the camera */
void stream_reset(const sim *s);
void stream_update(const sim *s, vec3 eye, float distance, int everything);
void stream_node_changed(u32 node);
u32 stream_node_tint(u32 node);                             /* the colour it stands in, for what falls in its place */
void stream_node_down(u32 node, int down);                  /* shown as gone whatever its state says, until taken back */
void stream_clear(vec3 pos, float radius);                  /* removes decoration where something was built */
