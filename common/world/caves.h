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
