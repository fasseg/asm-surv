/* Made by `assets caves shapes` from tools/assets/src/models/cave_plan.rs, like the boxes of these models in
 * common/data/models.def: change the plan there and make both again. */
#include "world/caves.h"

static const cave_volume den_air[] = {
    { { -3.2f, 0, -11.8f }, { 2.6f, 2.8f, -0.8f } },
    { { -2.8f, 0, -11.6f }, { 3, 3.9f, -5.4f } },
    { { 3, 0, -11.2f }, { 4, 2.8f, -6.4f } },
    { { -1.4f, 0, -0.8f }, { 1.6f, 2.4f, 0 } },
    { { -1.2f, 0, -9.6f }, { 3.4f, 3.3f, -5 } },
    { { 4, 0, -9.8f }, { 4.6f, 2.8f, -7.6f } },
    { { 2.6f, 0, -6.4f }, { 3.6f, 2.4f, -4.4f } },
    { { -0.8f, 2.4f, -0.8f }, { 1.2f, 2.8f, 0 } },
    { { -1.8f, 0, -0.8f }, { 1.8f, 1.4f, 0 } },
    { { -0.4f, 2.4f, -5 }, { 3, 3.3f, -4.8f } },
    { { 3.4f, 0.6f, -6.4f }, { 3.8f, 2.8f, -5.4f } },
    { { -1.6f, 0, -4.4f }, { 2.8f, 2.4f, -0.6f } },
    { { 4, 0, -7.6f }, { 4.2f, 1.4f, -7.4f } },
    { { 3, 2.4f, -5 }, { 3.2f, 2.8f, -4.8f } },
};
static const cave_spot den_spots[] = {
    { CAVE_ORE, { -2.1f, 0, -9.4f }, 1.04f },
    { CAVE_ORE, { -2.3f, 0, -6.4f }, 2.02f },
    { CAVE_ORE, { 3.3f, 0, -9.2f }, -1.09f },
    { CAVE_ORE, { 2.2f, 0, -10.7f }, -0.5f },
    { CAVE_LOOT, { 0.5f, 0, -10.7f }, 0.03f },
    { CAVE_LAIR, { 1, 0, -8.2f }, -0.08f },
    { CAVE_PROP, { 3.6f, 0, -7.3f }, -1.74f },
    { CAVE_PROP, { -0.7f, 0, -10.1f }, 0.51f },
    { CAVE_LIGHT, { -2.5f, 0, -7.3f }, 1.73f },
    { CAVE_LIGHT, { 1.3f, 0, -11.2f }, -0.2f },
};

static const cave_volume bend_air[] = {
    { { -3, 0, -19 }, { 2, 3.3f, -1.2f } },
    { { -3.4f, 0, -19 }, { 5.8f, 4.5f, -11.6f } },
    { { -4, 0, -11.8f }, { -3, 2.8f, -5.6f } },
    { { -1.6f, 0, -1.2f }, { 1.8f, 2.4f, 0 } },
    { { -4.4f, 0, -11 }, { -3, 1.4f, -4.6f } },
    { { -0.8f, 2.4f, -1.2f }, { 1.2f, 2.8f, 0 } },
    { { -4.2f, 1.4f, -10.4f }, { -4, 2.8f, -8.6f } },
    { { -1.8f, 0, -1.2f }, { -1.6f, 1.4f, 0 } },
    { { -3.6f, 1.4f, -5.6f }, { -3, 2.8f, -5 } },
    { { 5.8f, 0.6f, -15.6f }, { 6, 2.4f, -14.6f } },
};
static const cave_spot bend_spots[] = {
    { CAVE_ORE, { -2.2f, 0, -16.5f }, 1.21f },
    { CAVE_ORE, { 5, 0, -15.2f }, -1.57f },
    { CAVE_ORE, { 2.7f, 0, -13 }, -2.54f },
    { CAVE_ORE, { 3.9f, 0, -17.6f }, -0.84f },
    { CAVE_ORE, { -2.3f, 0, -14.6f }, 1.74f },
    { CAVE_LOOT, { 1.6f, 0, -18.1f }, -0.14f },
    { CAVE_LOOT, { -1.2f, 0, -17.4f }, 0.83f },
    { CAVE_LAIR, { 1.6f, 0, -15.6f }, -0.08f },
    { CAVE_PROP, { 0.3f, 0, -17.9f }, 0.32f },
    { CAVE_PROP, { 3.6f, 0, -13.9f }, -2.07f },
    { CAVE_LIGHT, { -2.8f, 0, -15.6f }, 1.47f },
    { CAVE_LIGHT, { 4.9f, 0, -14.1f }, -1.86f },
    { CAVE_LIGHT, { -1.2f, 0, -9.4f }, 2.75f },
};

static const cave_volume halls_air[] = {
    { { -2.4f, 0, -23 }, { 4.2f, 4.5f, -7.6f } },
    { { -2.8f, 0, -19.2f }, { 3, 2.8f, -0.8f } },
    { { 0, 0, -22.6f }, { 7.8f, 5.1f, -15 } },
    { { -4.6f, 0, -12.2f }, { 1.8f, 3.9f, -6.6f } },
    { { -3.8f, 0, -6.6f }, { 1.8f, 3.9f, -5.8f } },
    { { -5.8f, 0, -10.2f }, { -2.4f, 4.5f, -7.6f } },
    { { -1.8f, 0, -0.8f }, { 1.6f, 2.4f, 0 } },
    { { -3.8f, 0, -7.6f }, { 2, 3.3f, -5.4f } },
    { { -5, 0, -7.6f }, { -3.8f, 3.3f, -6.4f } },
    { { -0.8f, 2.4f, -0.8f }, { 1.2f, 2.8f, 0 } },
    { { 4.2f, 0, -15 }, { 5, 2.8f, -13.8f } },
    { { -2, 0, -0.8f }, { 2, 1.4f, 0 } },
    { { -4.6f, 0, -6.4f }, { -3.8f, 2.4f, -5.8f } },
    { { -5.6f, 0, -7.6f }, { -5, 2.8f, -7 } },
    { { -1.2f, 2.8f, -5.8f }, { 0.8f, 3.9f, -5.2f } },
    { { -2.8f, 3.9f, -7.6f }, { -2.4f, 4.5f, -6.8f } },
    { { -4, 0, -5.8f }, { -2.8f, 1.4f, -5.2f } },
    { { -4, 2.4f, -6.4f }, { -3.8f, 2.8f, -6 } },
};
static const cave_spot halls_spots[] = {
    { CAVE_ORE, { -4.3f, 0, -9.2f }, 1.26f },
    { CAVE_ORE, { -4.2f, 0, -7 }, 1.95f },
    { CAVE_ORE, { -2.3f, 0, -11.3f }, 0.34f },
    { CAVE_ORE, { 2.3f, 0, -7.2f }, -1.85f },
    { CAVE_ORE, { -1.6f, 0, -20 }, 1.29f },
    { CAVE_ORE, { -1.2f, 0, -16.7f }, 2.08f },
    { CAVE_ORE, { 6.4f, 0, -18.9f }, -1.54f },
    { CAVE_ORE, { 5.7f, 0, -16.6f }, -2.19f },
    { CAVE_ORE, { 4.4f, 0, -21.7f }, -0.56f },
    { CAVE_LOOT, { 1.8f, 0, -21.8f }, 0.26f },
    { CAVE_LOOT, { 6.3f, 0, -20.7f }, -1.1f },
    { CAVE_LOOT, { -4.9f, 0, -8.1f }, 1.6f },
    { CAVE_LAIR, { 3.2f, 0, -19.4f }, -0.14f },
    { CAVE_LAIR, { -1.8f, 0, -8 }, 0.15f },
    { CAVE_PROP, { 4, 0, -16.2f }, -2.65f },
    { CAVE_PROP, { 1.9f, 0, -6 }, -2.19f },
    { CAVE_PROP, { 3.1f, 0, -21.9f }, -0.16f },
    { CAVE_LIGHT, { -1.8f, 0, -18.9f }, 1.55f },
    { CAVE_LIGHT, { 6.9f, 0, -19.9f }, -1.32f },
    { CAVE_LIGHT, { 2.8f, 0, -9 }, -1.37f },
};

static const cave_volume long_air[] = {
    { { -2.2f, 0, -34.4f }, { 2.8f, 2.8f, -1 } },
    { { -3.8f, 0, -34 }, { 5, 5.1f, -27 } },
    { { -11.4f, 0, -21.6f }, { 0.4f, 3.9f, -16 } },
    { { -6.2f, 0, -16 }, { 0.4f, 3.9f, -13 } },
    { { 2.8f, 0, -27 }, { 3.6f, 2.8f, -21.8f } },
    { { -11.8f, 0, -22.6f }, { -7.2f, 3.3f, -18.8f } },
    { { -1.8f, 0, -1 }, { 1.6f, 2.4f, 0 } },
    { { -2.6f, 0, -13 }, { 3.6f, 2.8f, -4.8f } },
    { { -0.8f, 2.4f, -1 }, { 1.2f, 2.8f, 0 } },
    { { -6.8f, 0, -16 }, { -6.2f, 2.8f, -15.2f } },
    { { -3.4f, 0.6f, -13 }, { -2, 3.3f, -12.4f } },
    { { 1.6f, 0, -1 }, { 1.8f, 1.4f, 0 } },
};
static const cave_spot long_spots[] = {
    { CAVE_ORE, { -3.4f, 0, -14.8f }, 1.67f },
    { CAVE_ORE, { -10.9f, 0, -20 }, 1.68f },
    { CAVE_ORE, { -9.8f, 0, -21.6f }, 0.52f },
    { CAVE_ORE, { -2.9f, 0, -31.9f }, 1.22f },
    { CAVE_ORE, { -2.7f, 0, -29.8f }, 1.81f },
    { CAVE_ORE, { 3.9f, 0, -31.6f }, -1.28f },
    { CAVE_ORE, { 0.8f, 0, -33.4f }, -0.07f },
    { CAVE_LOOT, { -7.8f, 0, -20.8f }, -1.11f },
    { CAVE_LOOT, { -0.8f, 0, -33.3f }, 0.48f },
    { CAVE_LOOT, { 2, 0, -33 }, -0.53f },
    { CAVE_LAIR, { 0.8f, 0, -30.8f }, -0.02f },
    { CAVE_PROP, { 4, 0, -30.2f }, -1.69f },
    { CAVE_PROP, { -10.8f, 0, -18.9f }, 2.2f },
    { CAVE_PROP, { -3, 0, -13.2f }, 2.41f },
    { CAVE_LIGHT, { -2.1f, 0, -33 }, 0.84f },
    { CAVE_LIGHT, { 0.8f, 0, -14.2f }, -1.92f },
    { CAVE_LIGHT, { -7.3f, 0, -19.6f }, -1.91f },
};

/* top: of the air. The crag around the mouth is closed from outside down to z = -7.2, reaches up to 3.8 m beyond the
 * opening to the sides and 2 m above it. */
const cave_shape cave_shapes[] = {
    { "cave_den", den_air, COUNT(den_air), den_spots, COUNT(den_spots), 6.2f, 12, 3.9f, 1.8f, 2.8f },
    { "cave_bend", bend_air, COUNT(bend_air), bend_spots, COUNT(bend_spots), 6.2f, 19.2f, 4.5f, 1.8f, 2.8f },
    { "cave_halls", halls_air, COUNT(halls_air), halls_spots, COUNT(halls_spots), 8, 23.2f, 5.1f, 2, 2.8f },
    { "cave_long", long_air, COUNT(long_air), long_spots, COUNT(long_spots), 12, 34.6f, 5.1f, 1.8f, 2.8f },
};
const int cave_shape_count = COUNT(cave_shapes);
