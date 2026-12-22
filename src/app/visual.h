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
void vis_free(vis *v);
u32 vis_used(void);

/* Skinned models share a pool of private mesh copies per model */
typedef struct rig {
    vis v;
    int slot;                                               /* pool entry, -1 = rigid */
    int clip, last_clip; float time, last_time, fade;
    bone_pose global[MAX_BONES_PER_RIG];                    /* model space, for held things */
} rig;
int rig_create(rig *r, int pak_model, u32 tint);            /* 0 ok */
void rig_free(rig *r);
/* Advances and poses. clip: index into rig_clips. time < 0 lets it run by itself. */
enum { CLIP_IDLE, CLIP_WALK, CLIP_RUN, CLIP_ATTACK, CLIP_HIT, CLIP_DIE, CLIP_JUMP, CLIP_SWING, CLIP_AIM, CLIP_SHOOT, CLIP_CROUCH, CLIP_COUNT };
void rig_update(rig *r, int clip, float time, float dt, vec3 pos, quat rot, float scale, int pose);
void rig_follow(rig *r, const rig *leader, vec3 pos, quat rot, float scale);   /* clothes */
int rig_bone(const rig *r, const char *name, vec3 pos, quat rot, float scale, vec3 *out_pos, quat *out_rot); /* world space */

/* Props, nature and loot around the camera */
void stream_reset(const sim *s);
void stream_update(const sim *s, vec3 eye, float distance, int everything);
void stream_node_changed(u32 node);
void stream_clear(vec3 pos, float radius);                  /* removes decoration where something was built */
