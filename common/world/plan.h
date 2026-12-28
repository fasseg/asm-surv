/* Private to common/world: the coarse plan of a region. A pure function of the seed and the map, so the terrain, the POI list
 * and the layout can each rebuild it and agree without storing it in `terrain`. */
#pragma once
#include "world/world.h"

enum { PLAN_N = 257, PLAN_CELLS = PLAN_N * PLAN_N, PLAN_MAX_POINTS = 8192, PLAN_MAX_ROADS = 80, PLAN_MAX_RIVERS = 2, PLAN_RIVER_POINTS = 1024 };
#define PLAN_STEP 16.0f
#define ROAD_HALF 3.5f             /* flat half width of a road */
#define NO_POI 0xffff

typedef struct path_point { float x, z, w, y; } path_point;    /* w: river half width, y: river bed */
typedef struct path { int first, count; } path;

typedef struct world_plan {
    u64 seed;
    world_map map;
    float lake_x, lake_z, lake_r;  /* MAP_DRY: the lake all water runs to, and its cell */
    int lake;
    float macro[PLAN_CELLS];       /* as terrain_rows has it, without the detail octaves */
    float h[PLAN_CELLS];           /* after erosion and valleys */
    float area[PLAN_CELLS];        /* upstream cells */
    u8 biome[PLAN_CELLS], purity[PLAN_CELLS]; /* purity: weight of that biome, 0..255 */
    u8 sea[PLAN_CELLS];            /* below -1 m and joined to the map's edge, or the lake of MAP_DRY */
    int down[PLAN_CELLS], order[PLAN_CELLS];
    path_point river_points[PLAN_MAX_RIVERS][PLAN_RIVER_POINTS]; int river_count[PLAN_MAX_RIVERS], rivers;
    poi pois[MAX_POIS]; int poi_count;
    path roads[PLAN_MAX_ROADS]; int road_count;
    path_point points[PLAN_MAX_POINTS]; int point_count;
} world_plan;

world_plan *plan_create(u64 seed, world_map map);  /* free() it */
void plan_macro(u64 seed, world_map map, float *height, u8 *biome, u8 *purity);    /* terrain.c: macro heights on the plan grid */
void plan_lake(u64 seed, float *x, float *z, float *r);    /* terrain.c: where the lake of MAP_DRY lies, r to its shore */
extern const float poi_radius[POI_KIND_COUNT];

/* Distance from (x, z) to the segment, `t` where along it. */
static inline float segment_distance(float x, float z, const path_point *a, const path_point *b, float *t) {
    const float dx = b->x - a->x, dz = b->z - a->z, l2 = dx * dx + dz * dz;
    *t = l2 > 1e-6f ? clampf(((x - a->x) * dx + (z - a->z) * dz) / l2, 0, 1) : 0;
    const float ex = x - a->x - dx * *t, ez = z - a->z - dz * *t;
    return sqrtf(ex * ex + ez * ez);
}
float noise2(float x, float z, u32 seed);  /* about -1..1, one value per unit */
