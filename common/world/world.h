/* Terrain, biomes, weather and placement of nature and ruins. Deterministic from a seed, no engine dependency. */
#pragma once
#include "core/base.h"

enum { TERRAIN_N = 2049 };             /* samples per side */
#define TERRAIN_STEP 2.0f              /* metres between samples */
#define WORLD_HALF 2048.0f             /* the region spans -2048..2048 on x and z */
#define SEA_LEVEL 0.0f

typedef enum biome { BIOME_COAST, BIOME_DESERT, BIOME_FOREST, BIOME_HIGHLAND, BIOME_MARSH, BIOME_SAVANNA, BIOME_COUNT } biome;
extern const char *const biome_names[BIOME_COUNT];
/* Maps. 0 is the region every world was before there were others: whatever knows nothing of maps means that one. */
typedef enum world_map { MAP_REGION, MAP_DRY, MAP_COUNT } world_map;
extern const char *const map_names[MAP_COUNT];
extern const char *const map_ids[MAP_COUNT];           /* for options and the console */

/* Ground layers. splat holds eight 4-bit weights, layer n in bits 4n..4n+3, summing to 15. */
typedef enum ground { GROUND_SAND, GROUND_DUST, GROUND_GRASS, GROUND_FOREST, GROUND_ROCK, GROUND_SNOW, GROUND_MUD, GROUND_RUBBLE, GROUND_COUNT } ground;

/* A cave in a hillside. pos: the middle of the mouth, on the floor. As with buildings the way out is local +z, the cave lies towards -z. */
enum { MAX_CAVES = 24, WORLD_GEN = 1 };                /* WORLD_GEN: what new worlds are made as */
typedef struct cave { u8 shape, lair; vec3 pos; float yaw; } cave;      /* lair: something lives in it */

typedef struct terrain {
    u64 seed;
    float height[TERRAIN_N * TERRAIN_N];   /* row = z, column = x */
    u32 splat[TERRAIN_N * TERRAIN_N];
    u8 biome[TERRAIN_N * TERRAIN_N];
    u8 map;                                /* world_map */
    u8 gen;                                /* which making of that map: 0 the ground every world had at first, 1 with more hills and with caves */
    struct cave caves[MAX_CAVES]; int cave_count;   /* gen 1, see caves.h */
} terrain;

/* gen: 0..WORLD_GEN. A world that is new gets WORLD_GEN, one that was saved or that a server has the one it was made with */
void terrain_generate(terrain *t, u64 seed, world_map map, int gen); /* under 3 s on one core, or use threads=... via terrain_rows */
void terrain_rows(terrain *t, u64 seed, world_map map, int gen, int row0, int row1); /* thread-safe pure per-sample part; terrain_generate = rows + finish */
void terrain_finish(terrain *t);                           /* flattening for roads and POIs, erosion, splat */
/* Each cell is two triangles split along the (x+1,z)-(x,z+1) diagonal. The renderer uses the same split. */
float terrain_height(const terrain *t, float x, float z);
vec3 terrain_normal(const terrain *t, float x, float z);
/* The ground a thing at pos stands on, falls to or is stuck in. terrain_height wherever there is no cave: in a cave's
 * air it is the cave's floor, under that floor too, and in the rock beside or above a cave it is the surface again. */
float terrain_floor(const terrain *t, vec3 pos);
biome terrain_biome(const terrain *t, float x, float z);
ground terrain_ground(const terrain *t, float x, float z); /* heaviest layer */

/* Points of interest. Position 0 is always the start area, position 1 the climate station. */
typedef enum poi_kind { POI_START, POI_CLIMATE_STATION, POI_DROWNED_BLOCK, POI_GAS_STATION, POI_BUNKER, POI_FACTORY,
                        POI_RADIO_TOWER, POI_HOSPITAL, POI_CRASH_SITE, POI_CAMP, POI_KIND_COUNT } poi_kind;
extern const char *const poi_names[POI_KIND_COUNT];
const char *poi_name(world_map map, poi_kind kind);   /* what that map calls it: nothing drowned in the dry basin */
typedef struct poi { u8 kind, biome; float radius; vec3 pos; float yaw; } poi;

/* Static props: ruins, wrecks, rocks that can't be harvested. */
typedef struct prop { u16 model; u16 poi; vec3 pos; float yaw, scale; vec3 up; } prop;    /* model = index into content.models. up: (0,1,0) unless it lies on a slope */
/* Its turn in the world: about the upright axis first, then leant the short way until its own up is `up` */
static inline quat prop_turn(const prop *p) {
    const vec3 axis = v3(p->up.z, 0, -p->up.x);
    const float l = v3_len(axis);
    return l < 1e-5f ? quat_yaw(p->yaw) : quat_mul(quat_axis(v3_mul(axis, 1 / l), atan2f(l, p->up.y)), quat_yaw(p->yaw));
}
struct box; struct content;
/* Physics boxes only turn about the upright axis, so a leaning prop gets its model's boxes cut into upright steps that follow
 * the lean. Returns how many that makes, 0 if it stands upright and the model's own boxes do. out 0 only counts. */
int prop_boxes(const prop *p, const struct box *model, int count, struct box *out, int max);
typedef struct loot_spawn { u16 table; u16 poi; vec3 pos; float yaw; } loot_spawn;        /* table = index into content.loot */
typedef struct node_spawn { u16 type; vec3 pos; float yaw, scale; } node_spawn;           /* type = index into content.nodes */
/* The `up` of a node, worked out from the ground: rocks and what lies lean with their slope, all else is upright. Not stored,
 * so that a node is still what a save knows it by */
vec3 node_up(const terrain *t, const node_spawn *n, const struct content *c);

/* MAX_NODES: ten seeds have 28,600 to 31,200 nodes of the scatter and 31,000 to 36,000 trees of the woods. OLD_NODES is
 * what the scatter was thinned to before the woods came: it stays, or every node of an old world would move. */
enum { MAX_POIS = 64, MAX_PROPS = 16384, MAX_LOOT = 1024, OLD_NODES = 73728, MAX_NODES = 98304 };
typedef struct world_layout {
    poi pois[MAX_POIS]; int poi_count;
    prop props[MAX_PROPS]; int prop_count;
    loot_spawn loot[MAX_LOOT]; int loot_count;
    node_spawn nodes[MAX_NODES]; int node_count;
    int wood_count;                     /* so many nodes are the trees of the woods, which were decoration once: the last ones, but for */
    int cave_nodes;                     /* the ore in the caves, which comes behind them */
} world_layout;

int terrain_pois(const terrain *t, poi out[MAX_POIS]);     /* positions depend on the seed, the map and its gen only */
void world_populate(world_layout *out, const terrain *t, const struct content *c);

/* Decoration, made up on the fly around the camera: no collision, not part of the layout. */
typedef enum decor_kind { DECOR_FIR, DECOR_OAK, DECOR_KAREE_A, DECOR_KAREE_B, DECOR_KAREE_C, DECOR_TAAIBOS_A, DECOR_TAAIBOS_B, DECOR_QUIVER,
                          DECOR_SHRUB, DECOR_ROOTS, DECOR_STUMP, DECOR_STONES, DECOR_SAPLING, DECOR_COUNT, DECOR_NOTHING = DECOR_COUNT } decor_kind;
extern const char *const decor_models[DECOR_COUNT];
typedef struct decor { u8 kind; vec3 pos, up; float yaw, scale; } decor;
/* The tall kinds grow into trees: from scale `least` on one of them is the node `node` (0: never) and no decoration.
 * tall, wide: how high it is and how far its crown reaches, in metres at scale 1 */
typedef struct decor_tree { const char *node; float least, tall, wide; } decor_tree;
extern const decor_tree decor_trees[DECOR_COUNT];
enum { DECOR_TALL, DECOR_SMALL, DECOR_TREES, DECOR_CELL = 64 };
/* What stands in the square from (x0, z0): bushes and saplings, the small things only seen from near, or the trees
 * among the bushes. Each square is made up by itself: the layout and whoever draws ask for squares of DECOR_CELL metres. */
int world_decor(const terrain *t, float x0, float z0, float size, int set, decor *out, int max);

/* Weather. Seasons last `season_days`. */
typedef enum season { SEASON_THAW, SEASON_SCORCH, SEASON_STORM, SEASON_FROST, SEASON_COUNT } season;
typedef enum weather_kind { WEATHER_CLEAR, WEATHER_OVERCAST, WEATHER_RAIN, WEATHER_ACID_RAIN, WEATHER_DUST_STORM,
                            WEATHER_HEAT_WAVE, WEATHER_BLIZZARD, WEATHER_FLOOD, WEATHER_KIND_COUNT } weather_kind;
extern const char *const season_names[SEASON_COUNT];     /* the ids, for the console */
const char *season_name(world_map map, season s);        /* what that map's people call it: Bloom, Scorch, Rains, Cool in the dry basin */
extern const char *const weather_names[WEATHER_KIND_COUNT];

typedef struct weather {
    u8 kind, next, season, map;         /* map: world_map, set by whoever owns the weather. Saved in what was a spare byte */
    float intensity;        /* 0..1, ramps in and out */
    float remaining;        /* seconds until the next change */
    float wind, wind_yaw;   /* m/s */
    float cloud, rain, snow, dust, acid; /* 0..1, what the renderer shows */
    float flood;            /* metres above SEA_LEVEL */
} weather;

#define DAY_SECONDS 1440.0f           /* one day in game time takes this many real seconds */
enum { SEASON_DAYS = 6 };
void weather_init(weather *w, rng *r);                   /* the region's */
void weather_begin(weather *w, rng *r, world_map map);   /* that map's: its odds decide the first forecast already */
void weather_tick(weather *w, rng *r, double time_seconds, float dt);
void weather_force(weather *w, weather_kind kind, float seconds);
float day_fraction(double time_seconds);                   /* 0 midnight, 0.5 noon. The game starts at 0.33 on day 0 */
int day_index(double time_seconds);
float sun_height(double time_seconds);                     /* -1..1, above 0 is day */
vec3 sun_direction(double time_seconds);                   /* unit vector towards the sun */
float air_temperature(const weather *w, biome b, double time_seconds, float altitude);  /* Celsius */
float biome_toxicity(const weather *w, biome b, float altitude);                        /* 0..1 per second scale */
float biome_radiation(biome b);
