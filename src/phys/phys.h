/* Collision against terrain and yaw-rotated boxes. No engine dependency. */
#pragma once
#include "world/world.h"

typedef struct box { vec3 center, half; } box;             /* in the body's local space */

typedef enum body_kind { BODY_NONE, BODY_TERRAIN, BODY_PROP, BODY_PIECE, BODY_NODE, BODY_CREATURE, BODY_PLAYER, BODY_LOOT, BODY_DROP } body_kind;
#define BODY_BIT(k) (1u << (k))
#define BODY_SOLID (BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE) | BODY_BIT(BODY_LOOT))

enum { PHYS_MAX_BODIES = 262144, PHYS_NONE = 0xffffffff };
typedef struct phys_body {
    vec3 pos; float yaw, scale;
    const box *boxes;        /* owned by the caller, must outlive the body */
    u16 box_count; u8 kind, flags;
    u32 owner;               /* index in the owner's own table */
    float radius;            /* of a sphere around pos containing all boxes, filled by phys_add */
    u32 next[4];             /* grid links, internal */
} phys_body;

typedef struct phys phys;    /* opaque, one big allocation */
phys *phys_create(const terrain *t);
void phys_destroy(phys *p);
u32 phys_add(phys *p, body_kind kind, u32 owner, vec3 pos, float yaw, float scale, const box *boxes, int box_count); /* PHYS_NONE when full */
void phys_remove(phys *p, u32 body);
void phys_move(phys *p, u32 body, vec3 pos, float yaw);
const phys_body *phys_get(const phys *p, u32 body);
void phys_set_solid(phys *p, u32 body, int solid);         /* open doors */

typedef struct ray_hit { float t; vec3 pos, normal; u32 body, owner; body_kind kind; } ray_hit;
int phys_raycast(const phys *p, vec3 origin, vec3 dir, float max_t, u32 kinds, u32 ignore_body, ray_hit *out); /* dir is a unit vector */
int phys_overlap(const phys *p, vec3 pos, float yaw, const box *boxes, int box_count, u32 kinds, float shrink, u32 *bodies, int max);
int phys_sphere(const phys *p, vec3 center, float radius, u32 kinds, u32 *bodies, int max);

typedef struct capsule_state { vec3 pos; vec3 vel; u8 grounded, touching_wall; vec3 ground_normal; u32 ground_body; } capsule_state;
/* pos is the feet. Slides, steps up to step_height, never tunnels at up to 60 m/s with dt = 1/60. */
void phys_capsule_move(const phys *p, capsule_state *c, float radius, float height, float step_height, float dt, u32 kinds, u32 ignore_body);
