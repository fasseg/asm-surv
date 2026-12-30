/* Undergrowth, thickets and debris to look at: nothing collides with them, nothing is saved.
 * A pure function of the terrain and the cell, so every visit finds the same.
 * What has grown above a man's head among them is a tree like any other: the layout takes those as nodes. */
#include "world/caves.h"
#include "world/plan.h"

const char *const decor_models[DECOR_COUNT] = { "deco_fir", "deco_oak", "deco_karee_a", "deco_karee_b", "deco_karee_c", "deco_taaibos_a", "deco_taaibos_b", "deco_quiver",
    "deco_shrub", "deco_roots", "deco_stump", "deco_stones", "deco_sapling" };

/* What looks like a tree is one. Below `least` it is a sapling or a bush to look at */
const decor_tree decor_trees[DECOR_COUNT] = {
    [DECOR_FIR] = { "tree_fir", 0.34f, 5.4f, 2.0f }, [DECOR_OAK] = { "tree_oak", 0, 6.6f, 3.1f }, [DECOR_KAREE_A] = { "tree_karee_a", 0.53f, 3.4f, 2.5f },
    [DECOR_KAREE_B] = { "tree_karee_b", 0.75f, 2.4f, 1.6f }, [DECOR_TAAIBOS_A] = { "tree_taaibos", 0.75f, 2.4f, 1.0f }, [DECOR_QUIVER] = { "tree_quiver", 0.64f, 2.8f, 0.9f } };

typedef struct choice { u8 kind; float share, min, max; } choice;    /* shares of one list add up to 1 */
/* Dead trees, branches and loose stones are not among these: what looks as if it could be used is a node and can be.
 * DECOR_NOTHING keeps the share branches once had, so everything else stands where it always stood */
static const choice tall[BIOME_COUNT][6] = {
    [BIOME_COAST]    = { { DECOR_KAREE_A, .25f, .7f, 1.2f }, { DECOR_KAREE_B, .25f, .7f, 1.3f }, { DECOR_TAAIBOS_A, .2f, .7f, 1.2f }, { DECOR_OAK, .15f, .35f, .6f }, { DECOR_KAREE_A, .15f, .5f, .9f } },
    [BIOME_DESERT]   = { { DECOR_KAREE_C, .32f, .6f, 1.1f }, { DECOR_TAAIBOS_B, .25f, .6f, 1.1f }, { DECOR_QUIVER, .25f, .6f, 1.3f }, { DECOR_TAAIBOS_B, .18f, .4f, .8f } },
    [BIOME_FOREST]   = { { DECOR_FIR, .52f, .3f, .8f }, { DECOR_OAK, .18f, .35f, .65f }, { DECOR_TAAIBOS_A, .12f, .7f, 1.2f }, { DECOR_KAREE_B, .1f, .7f, 1.1f }, { DECOR_KAREE_B, .08f, .5f, .9f } },
    [BIOME_HIGHLAND] = { { DECOR_FIR, .7f, .25f, .7f }, { DECOR_TAAIBOS_B, .16f, .4f, .8f }, { DECOR_TAAIBOS_B, .14f, .6f, 1.f } },
    [BIOME_MARSH]    = { { DECOR_OAK, .3f, .35f, .7f }, { DECOR_TAAIBOS_A, .3f, .7f, 1.2f }, { DECOR_KAREE_A, .2f, .7f, 1.1f }, { DECOR_KAREE_A, .2f, .5f, .9f } },
    /* thorn trees and bushes; how many depends on the ground, see world_decor */
    [BIOME_SAVANNA]  = { { DECOR_KAREE_A, .28f, .6f, 1.25f }, { DECOR_TAAIBOS_A, .22f, .6f, 1.2f }, { DECOR_KAREE_C, .2f, .6f, 1.1f }, { DECOR_QUIVER, .15f, .6f, 1.3f }, { DECOR_TAAIBOS_B, .15f, .5f, 1.f } } };
static const float tall_share[BIOME_COUNT] = { .15f, .06f, .3f, .17f, .27f, .06f };
static const choice low[BIOME_COUNT][6] = {
    [BIOME_COAST]    = { { DECOR_STONES, .45f, .7f, 1.8f }, { DECOR_SHRUB, .35f, .6f, 1.f }, { DECOR_NOTHING, .2f, .8f, 1.4f } },
    [BIOME_DESERT]   = { { DECOR_STONES, .75f, .7f, 2.2f }, { DECOR_SHRUB, .15f, .4f, .8f }, { DECOR_NOTHING, .1f, .8f, 1.3f } },
    [BIOME_FOREST]   = { { DECOR_SAPLING, .3f, .7f, 1.4f }, { DECOR_NOTHING, .28f, .8f, 1.6f }, { DECOR_SHRUB, .24f, .7f, 1.2f }, { DECOR_STONES, .11f, .7f, 1.8f }, { DECOR_ROOTS, .03f, .5f, .9f }, { DECOR_STUMP, .04f, .6f, 1.f } },
    [BIOME_HIGHLAND] = { { DECOR_STONES, .6f, .7f, 2.4f }, { DECOR_SAPLING, .2f, .6f, 1.2f }, { DECOR_NOTHING, .1f, .8f, 1.4f }, { DECOR_SHRUB, .1f, .5f, .9f } },
    [BIOME_MARSH]    = { { DECOR_SHRUB, .5f, .7f, 1.2f }, { DECOR_NOTHING, .25f, .8f, 1.6f }, { DECOR_ROOTS, .1f, .5f, 1.f }, { DECOR_STONES, .15f, .7f, 1.3f } },
    [BIOME_SAVANNA]  = { { DECOR_SHRUB, .45f, .5f, 1.f }, { DECOR_STONES, .35f, .7f, 2.f }, { DECOR_NOTHING, .2f, .8f, 1.3f } } };
static const float low_share[BIOME_COUNT] = { .1f, .1f, .3f, .14f, .22f, .1f };

int world_decor(const terrain *t, float x0, float z0, float size, int set, decor *out, int max) {
    const int near = set == DECOR_SMALL;
    const u32 seed = hash_u32((u32)t->seed) + (near ? 7000 : 6000);
    rng r = rng_seed(t->seed ^ (u64)(u32)(int)x0 << 32 ^ (u32)(int)z0 ^ (near ? 0xdec0ull : 0xdec1ull));
    const int side = (int)(size / (near ? 3.6f : 5.3f));
    const float step = size / (float)side;
    int n = 0;
    for (int k = 0; k < side * side && n < max; k++) {
        const float x = x0 + ((float)(k % side) + rng_f(&r)) * step, z = z0 + ((float)(k / side) + rng_f(&r)) * step;
        const float chance = rng_f(&r), pick = rng_f(&r), grow = rng_f(&r), yaw = rng_f(&r) * 2 * PI_F;
        if (fabsf(x) > WORLD_HALF - 110 || fabsf(z) > WORLD_HALF - 110) continue;
        if (t->cave_count && cave_mouth(t, x, z) >= 0) continue;
        const biome w = terrain_biome(t, x, z);
        /* Thickets with clearings between them; small things gather below the big ones */
        const float thick = smoothf(-0.25f, 0.45f, noise2(x / 47, z / 47, seed % 6000) + 0.45f * noise2(x / 15, z / 15, seed % 6000 + 1));
        const float y = terrain_height(t, x, z);
        const vec3 up = terrain_normal(t, x, z);
        /* Broken rock lies below walls */
        const float slope = sqrtf(up.x * up.x + up.z * up.z) + 1e-4f;
        const int scree = near && slope > 0.04f && terrain_height(t, x - up.x / slope * 8, z - up.z / slope * 8) - y > 6;
        const int cx = (int)((x + WORLD_HALF) / TERRAIN_STEP + 0.5f), cz = (int)((z + WORLD_HALF) / TERRAIN_STEP + 0.5f);
        const u32 s = t->splat[cz * TERRAIN_N + cx];
        float share = (near ? low_share : tall_share)[w];
        /* The savanna: thin on the dust, thick in the green by the water, nothing on the dunes and the sand flats */
        if (w == BIOME_SAVANNA) { const float green = (float)(s >> 8 & 15) / 15; share = (s & 15) > 8 ? 0 : near ? 0.05f + 0.2f * green : 0.02f + 0.34f * green * green; }
        if (chance > (scree ? 0.55f : share * (0.12f + 1.5f * thick))) continue;
        if (y < 0.35f || up.y < (near ? 0.72f : 0.78f) || (s >> 28) > 2) continue;           /* rubble: roads and yards */
        const u32 rock = (s >> 16 & 15) + (s >> 20 & 15);
        const choice *c = (near ? low : tall)[w];
        float sum = c->share;
        while (sum <= pick && c[1].share > 0) sum += (++c)->share;
        if (rock > 9 && c->kind != DECOR_FIR && c->kind != DECOR_STONES) continue;
        if (rock > 9 && c->kind == DECOR_FIR && grow > 0.6f) continue;
        if (scree) while (c->kind != DECOR_STONES) c = c->share > 0 && c[1].share > 0 ? c + 1 : low[w];
        if (c->kind == DECOR_NOTHING) continue;
        const float scale = lerpf(c->min, c->max, grow * grow) * (scree ? 1.5f : 1);
        if ((set == DECOR_TREES) != (!near && decor_trees[c->kind].node && scale >= decor_trees[c->kind].least)) continue;
        out[n++] = (decor){ c->kind, v3(x, y - (1 - up.y) * scale * (near ? 0.15f : 0.5f), z), up, yaw, scale };
    }
    return n;
}
