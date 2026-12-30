/* The shapes caves come in. Where they lie is in terrain.caves, chosen by terrain_finish. No engine dependency. */
#pragma once
#include "world/world.h"

/* Local space of a cave: the origin is the middle of the mouth on the floor, +z leads out, the cave lies towards -z.
 * The walls, floor and ceiling are the collision boxes of the model, upright and along the axes like all boxes. */
typedef struct cave_volume { vec3 lo, hi; } cave_volume;     /* air. Together they cover all of the inside and reach out to the mouth (z = 0) */
typedef enum cave_use { CAVE_ORE, CAVE_LOOT, CAVE_LAIR, CAVE_PROP, CAVE_LIGHT, CAVE_USE_COUNT } cave_use;   /* light: a faint one, such as glowing fungus */
typedef struct cave_spot { u8 use; vec3 pos; float yaw; } cave_spot;     /* on the floor; ore may lean on a wall */
typedef struct cave_shape {
    const char *model;                  /* in models.def */
    const cave_volume *volumes; int volume_count;
    const cave_spot *spots; int spot_count;
    float half, depth, top;             /* what the whole model takes: x from -half to half, z down to -depth, y up to top. The ground above must be higher */
    float mouth_half, mouth_top;        /* the opening in the hillside */
} cave_shape;
extern const cave_shape cave_shapes[];
extern const int cave_shape_count;

/* ---- where they lie in the world (caves.c) ---- */
/* Under the ground's surface there is rock, but for the air of caves: their volumes, CAVE_GROW wider to the sides, the back
 * and the top, half a wall. Where the surface itself runs through that air there is no ground: the mouth. Rays, bodies and
 * the picture all go by this one rule. */
#define CAVE_GROW 0.3f
#define CAVE_CRAG 7.2f                 /* the first metres of every shape stand out of the hill as a crag that is closed from outside. Behind it the hill covers all */
#define CAVE_APART 200.0f              /* mouths are at least this far from each other */
#define CAVE_EARLY_NEAR 300.0f         /* one cave lies between this and CAVE_EARLY_FAR from the start, and none nearer */
#define CAVE_EARLY_FAR 700.0f
#define CAVE_LAIR_FAR 760.0f           /* nearer to the start nothing lives in a cave: further than what the first days keep away, see too_early */
enum { CAVE_REACH = 48,                /* no air of a cave is further from the middle of its mouth, seen from above */
       CAVE_TEST = 255 };              /* cave.shape of the one below */
const cave_shape *cave_shape_of(const cave *c);
vec3 cave_model_pos(const cave *c);    /* where its model stands, turned like the cave */
/* A volume as it lies in the world. Inside: |cos dx - sin dz| < half.x, |dy| < half.y, |sin dx + cos dz| < half.z, d from the centre */
typedef struct cave_box { vec3 center; float sin; vec3 half; float cos; } cave_box;
int caves_air(const terrain *t, vec3 from, float range, cave_box *out, int max);   /* of the caves whose mouths are within range, the nearest first, whole caves only */
int cave_mouth(const terrain *t, float x, float z);                                    /* the cave before whose mouth that is, where the ground is cut and the way in leads. -1: none */
int cave_in(const terrain *t, vec3 pos);                                           /* the cave in whose air pos lies, -1: none */
int cave_touches(const terrain *t, vec3 center, vec3 half, float yaw);                     /* the cave whose air a box reaches into, turned by yaw about its middle. -1: none */
/* surface: terrain_height there. See terrain_floor, which is this for whoever has no height yet */
float cave_floor(const terrain *t, vec3 pos, float surface);
/* A ray from o along d has met the surface at `at`, or starts below it with at 0. Gives `at` back if that is rock, else
 * where the ray leaves the air again, with the normal of the side it leaves through; max_t if it does not that soon. */
float cave_through(const terrain *t, vec3 o, vec3 d, float at, float max_t, vec3 *normal);

/* A cave to try things on until the real shapes are there: the bunker's shell let into a hillside, its door the mouth.
 * cave_test_add puts one with its mouth at x, z looking along yaw and levels the ground in front; -1 if there is no room.
 * cave_test_site finds a hillside of about 30 degrees for it, the nearest to the start. For tests/test_caves.c only: worlds
 * that are played have the shapes of cave_shapes.c where caves_place puts them. */
int cave_test_add(terrain *t, float x, float z, float yaw);
int cave_test_site(const terrain *t, vec3 *pos, float *yaw);
