/* Private to common/world: the coarse plan of a region. A pure function of the seed, the map and its gen, so the terrain, the POI list
 * and the layout can each rebuild it and agree without storing it in `terrain`. */
#pragma once
#include "world/world.h"

enum { PLAN_N = 257, PLAN_CELLS = PLAN_N * PLAN_N, PLAN_MAX_POINTS = 8192, PLAN_MAX_ROADS = 80, PLAN_MAX_RIVERS = 20, PLAN_RIVER_POINTS = 1024, PLAN_MAX_PANS = 16 };
#define PLAN_STEP 16.0f
#define ROAD_HALF 3.5f             /* flat half width of a road */
#define NO_POI 0xffff

typedef struct path_point { float x, z, w, y; } path_point;    /* w: river half width, y: river bed */
typedef struct path { int first, count; } path;

/* The dry country (MAP_DRY) has one biome and several lands. The lake lies near the middle with a low plain around it,
 * a range of hills stands on one side, mesas and a dune field to the left and right of it. What is none of them
 * rises between them. A sample's weights of these travel where the region has its biome weights. */
enum { ZONE_PLAIN, ZONE_DUNES, ZONE_MESA, ZONE_HILLS, ZONE_SPARE, ZONE_BETWEEN, ZONE_COUNT };
static_assert((int)ZONE_COUNT == (int)BIOME_COUNT);
typedef struct dry_land {
    float lake_x, lake_z, lake_r, lake_c, lake_s, lake_k;   /* an ellipse of lake_r * lake_k by lake_r / lake_k, turned */
    float plain;                                            /* how far the plain reaches from the lake, give or take a fifth */
    float hill_x, hill_z, hill_c, hill_s, hill_len, hill_top;   /* the range: middle, direction, half length, height of its crests */
    float mesa_x, mesa_z, mesa_r, dune_x, dune_z, dune_r;
    float ridge_x, ridge_z, ridge_c, ridge_s, ridge_len, ridge_top;     /* a second, lower back of rock, where bed 2 begins */
    int more; float more_x, more_z, more_c, more_s, more_len, more_top; /* gen 1: a third back, lower still, where there is room for it */
    int flats; float flat_x[2], flat_z[2], flat_r[2], flat_y[2];        /* dead level pans of pale sand in the land between */
    int beds; float bed_c[5], bed_s[5], bed_far[5];         /* main beds: which way each lies from the lake, and how far the plain
                                                               reaches out along it, in parts of `plain`. 0 the hills, 1 the mesas */
} dry_land;

typedef struct world_plan {
    u64 seed;
    world_map map; int gen;
    dry_land land;                 /* MAP_DRY */
    int lake;                      /* MAP_DRY: the cell all water runs to */
    u8 zone[PLAN_CELLS];           /* MAP_DRY: the heaviest ZONE_ */
    path_point pans[PLAN_MAX_PANS]; int pan_count;  /* MAP_DRY: waterholes. w: radius of the water, y: its bottom */
    float macro[PLAN_CELLS];       /* as terrain_rows has it, without the detail octaves */
    float h[PLAN_CELLS];           /* after erosion and valleys */
    float area[PLAN_CELLS];        /* upstream cells */
    u8 biome[PLAN_CELLS], purity[PLAN_CELLS]; /* purity: weight of that biome, 0..255 */
    u8 sea[PLAN_CELLS];            /* below -1 m and joined to the map's edge, or the lake of MAP_DRY */
    int down[PLAN_CELLS], order[PLAN_CELLS];
    /* The region has two rivers. MAP_DRY has beds that run dry (wadis), main ones and their side arms: y below 0 holds water */
    path_point river_points[PLAN_MAX_RIVERS][PLAN_RIVER_POINTS]; int river_count[PLAN_MAX_RIVERS], rivers;
    poi pois[MAX_POIS]; int poi_count;
    path roads[PLAN_MAX_ROADS]; int road_count;
    path_point points[PLAN_MAX_POINTS]; int point_count;
} world_plan;

world_plan *plan_create(u64 seed, world_map map, int gen);  /* free() it */
void plan_macro(u64 seed, world_map map, int gen, float *height, u8 *biome, u8 *purity, u8 *zone);  /* terrain.c: macro heights on the plan grid */
dry_land plan_land(u64 seed, int gen);      /* terrain.c: where the lands of MAP_DRY lie */
extern const float poi_radius[POI_KIND_COUNT];
/* caves.c: where the caves of gen 1 lie, and the ground in front of their mouths. road, wet: where those are, as terrain_finish has them */
void caves_place(terrain *t, const world_plan *p, const u8 *road, const u8 *wet);

/* Distance from (x, z) to the segment, `t` where along it. */
static inline float segment_distance(float x, float z, const path_point *a, const path_point *b, float *t) {
    const float dx = b->x - a->x, dz = b->z - a->z, l2 = dx * dx + dz * dz;
    *t = l2 > 1e-6f ? clampf(((x - a->x) * dx + (z - a->z) * dz) / l2, 0, 1) : 0;
    const float ex = x - a->x - dx * *t, ez = z - a->z - dz * *t;
    return sqrtf(ex * ex + ez * ez);
}
float noise2(float x, float z, u32 seed);  /* about -1..1, one value per unit */
