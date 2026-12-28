/* Seasons, weather and the sky. Random numbers are drawn only when the weather changes, so the tick rate does not matter. */
#include "world/world.h"

const char *const season_names[SEASON_COUNT] = { "Thaw", "Scorch", "Storm", "Frost" };
/* What people call it: the dry basin has no thaw and no frost */
const char *season_name(world_map map, season s) {
    static const char *const dry[SEASON_COUNT] = { "Bloom", "Scorch", "Rains", "Cool" };
    return map == MAP_DRY ? dry[s] : season_names[s];
}
const char *const weather_names[WEATHER_KIND_COUNT] = { "Clear", "Overcast", "Rain", "Acid Rain", "Dust Storm", "Heat Wave", "Blizzard", "Flood" };

#define START_FRACTION 0.33
#define RAMP 45.0f                 /* seconds for weather to come or go */

float day_fraction(double time_seconds) { const double d = time_seconds / DAY_SECONDS + START_FRACTION; return minf((float)(d - floor(d)), 0x1.fffffep-1f); }
int day_index(double time_seconds) { return (int)floor(time_seconds / DAY_SECONDS + START_FRACTION); }
vec3 sun_direction(double time_seconds) {
    /* Rises in the east (+x), stands in the south (+z) at noon. */
    const float a = (day_fraction(time_seconds) - 0.25f) * 2 * PI_F, tilt = 0.5f;
    return v3(cosf(a), sinf(a) * cosf(tilt), sinf(a) * sinf(tilt));
}
float sun_height(double time_seconds) { return -cosf(day_fraction(time_seconds) * 2 * PI_F); }

static season season_at(double time) { return (season)(((day_index(time) / SEASON_DAYS) % SEASON_COUNT + SEASON_COUNT) % SEASON_COUNT); }

/* How likely each weather follows the current one. Severe weather never follows itself directly.
 * The dry basin: mostly clear, rain in its wet season for the collectors, no snow, no acid, and nothing floods. */
static const u8 odds[MAP_COUNT][SEASON_COUNT][WEATHER_KIND_COUNT] = { [MAP_REGION] = {
    /*               clear over rain acid dust heat bliz flood */
    [SEASON_THAW]   = { 34, 26, 24, 4, 2, 0, 1, 5 },
    [SEASON_SCORCH] = { 40, 10, 3, 3, 18, 24, 0, 0 },
    [SEASON_STORM]  = { 10, 24, 30, 16, 4, 0, 0, 16 },
    [SEASON_FROST]  = { 28, 34, 0, 0, 0, 0, 30, 0 },
}, [MAP_DRY] = {
    [SEASON_THAW]   = { 46, 28, 12, 0, 2, 0, 0, 0 },
    [SEASON_SCORCH] = { 58, 14, 2, 0, 5, 10, 0, 0 },
    [SEASON_STORM]  = { 16, 34, 40, 0, 0, 0, 0, 0 },
    [SEASON_FROST]  = { 60, 30, 3, 0, 3, 0, 0, 0 },
} };
static const float lasts[MAP_COUNT][WEATHER_KIND_COUNT][2] = {
    [MAP_REGION] = { { 260, 620 }, { 200, 480 }, { 150, 420 }, { 110, 240 }, { 130, 300 }, { 300, 620 }, { 160, 380 }, { 240, 420 } },
    /* the dust is over before it has done much, the kinds it never has last as long as when the console calls them */
    [MAP_DRY]    = { { 260, 620 }, { 200, 480 }, { 150, 420 }, { 110, 240 }, { 60, 110 }, { 240, 420 }, { 160, 380 }, { 240, 420 } },
};
/* What each weather looks like at full strength. */
typedef struct look { float cloud, rain, snow, dust, acid, wind, flood; } look;
static const look looks[WEATHER_KIND_COUNT] = {
    [WEATHER_CLEAR] = { 0.12f, 0, 0, 0, 0, 3, 0 }, [WEATHER_OVERCAST] = { 0.75f, 0, 0, 0, 0, 5, 0 }, [WEATHER_RAIN] = { 0.9f, 0.75f, 0, 0, 0, 8, 0.15f },
    [WEATHER_ACID_RAIN] = { 0.95f, 0.65f, 0, 0, 1, 7, 0.1f }, [WEATHER_DUST_STORM] = { 0.5f, 0, 0, 1, 0, 21, 0 }, [WEATHER_HEAT_WAVE] = { 0, 0, 0, 0.12f, 0, 1.5f, 0 },
    [WEATHER_BLIZZARD] = { 1, 0, 1, 0, 0, 19, 0 }, [WEATHER_FLOOD] = { 1, 1, 0, 0, 0, 13, 1.7f },
};

static weather_kind pick(rng *r, world_map map, season s, weather_kind now) {
    u32 weight[WEATHER_KIND_COUNT], total = 0;
    for (int k = 0; k < WEATHER_KIND_COUNT; k++) {
        u32 w = odds[map][s][k];
        if (k == (int)now) w = k <= WEATHER_RAIN ? w / 3 : 0;
        /* Clouds gather before it pours. */
        const int wet = k == WEATHER_RAIN || k == WEATHER_ACID_RAIN || k == WEATHER_FLOOD || k == WEATHER_BLIZZARD;
        if (wet) w = now == WEATHER_OVERCAST || now == WEATHER_RAIN ? w * 2 : now == WEATHER_CLEAR ? w / 2 + (w > 0) : w;
        total += weight[k] = w;
    }
    u32 at = rng_below(r, total);
    for (int k = 0; k < WEATHER_KIND_COUNT; k++) { if (at < weight[k]) return (weather_kind)k; at -= weight[k]; }
    return WEATHER_CLEAR;
}
static float duration(rng *r, world_map map, weather_kind k) { return rng_range(r, lasts[map][k][0], lasts[map][k][1]); }
static float approach(float v, float to, float step) { return v < to ? minf(v + step, to) : maxf(v - step, to); }

void weather_begin(weather *w, rng *r, world_map map) {
    memset(w, 0, sizeof *w);
    w->map = (u8)map;
    w->kind = WEATHER_CLEAR; w->season = SEASON_THAW; w->next = (u8)pick(r, map, SEASON_THAW, WEATHER_CLEAR);
    w->intensity = 1; w->remaining = duration(r, map, WEATHER_CLEAR) + 200;  /* a calm start */
    w->cloud = looks[WEATHER_CLEAR].cloud; w->wind = looks[WEATHER_CLEAR].wind;
}
void weather_init(weather *w, rng *r) { weather_begin(w, r, MAP_REGION); }

void weather_tick(weather *w, rng *r, double time_seconds, float dt) {
    const world_map map = w->map < MAP_COUNT ? (world_map)w->map : MAP_REGION;
    w->season = (u8)season_at(time_seconds);
    w->remaining -= dt;
    while (w->remaining <= 0) {
        w->kind = w->next; w->intensity = 0; w->remaining += duration(r, map, (weather_kind)w->kind);
        w->next = (u8)pick(r, map, season_at(time_seconds + w->remaining), (weather_kind)w->kind);
    }
    w->intensity = approach(w->intensity, minf(w->remaining / RAMP, 1), dt / RAMP);

    const look *l = looks + w->kind; const float k = w->intensity, s = dt / 30;
    w->cloud = approach(w->cloud, lerpf(minf(l->cloud, 0.3f), l->cloud, k), s);
    w->rain = approach(w->rain, l->rain * k, s * 2); w->snow = approach(w->snow, l->snow * k, s * 2);
    w->dust = approach(w->dust, l->dust * k, s * 2); w->acid = approach(w->acid, l->acid * k, s * 2);
    /* Water rises over minutes and takes longer to run off. Not in the dry basin: it has no sea, and what falls seeps away */
    const float level = map == MAP_DRY ? 0 : l->flood * k + (w->season == SEASON_STORM ? 0.12f : 0);
    w->flood = approach(w->flood, level, dt * (level > w->flood ? 1 / 75.f : 1 / 220.f));
    const float t = (float)fmod(time_seconds, 86400.0);                       /* small enough for float sines */
    const float gust = 1 + 0.22f * sinf(t * 0.37f) + 0.13f * sinf(t * 0.91f + 1) + 0.08f * sinf(t * 2.3f);
    w->wind = approach(w->wind, lerpf(3, l->wind, k) * gust, dt * 1.2f);
    w->wind_yaw = 1.7f * sinf(t / 977) + 0.8f * sinf(t / 311 + 2) + 0.25f * sinf(t / 41);
}

void weather_force(weather *w, weather_kind kind, float seconds) {
    if (w->kind != kind) { w->kind = (u8)kind; w->intensity = 0; }
    w->next = kind == WEATHER_CLEAR ? WEATHER_OVERCAST : WEATHER_CLEAR;
    w->remaining = maxf(seconds, 0.01f);
}

/* Mean and half the swing between night and day. The savanna never leaves what a bare body holds by itself (survival.c:
 * 15 to 33 degrees at rest, ten less when soaked, wind below 20): no colder than 22, no hotter than 30.5, 32 in its heat. */
static const float climate[SEASON_COUNT][BIOME_COUNT][2] = {
    [SEASON_THAW]   = { { 10, 3.5f }, { 20, 13 }, { 8, 6 }, { -5, 7 }, { 11, 4 }, { 26, 3.5f } },
    [SEASON_SCORCH] = { { 27, 5 }, { 30, 14 }, { 25, 8 }, { 8, 8 }, { 28, 5 }, { 27, 3.5f } },
    [SEASON_STORM]  = { { 14, 3 }, { 21, 10 }, { 11, 5 }, { -4, 5 }, { 15, 3 }, { 25.5f, 2.5f } },
    [SEASON_FROST]  = { { -2, 4 }, { 2, 11 }, { -9, 6 }, { -22, 8 }, { -3, 4 }, { 25, 2.5f } },
};
float air_temperature(const weather *w, biome b, double time_seconds, float altitude) {
    static const float usual[BIOME_COUNT] = { 2, 30, 25, 170, 2, 10 };            /* the table holds at this height */
    const season s = season_at(time_seconds), then = (season)((s + 1) % SEASON_COUNT);
    const double days = time_seconds / DAY_SECONDS + START_FRACTION;
    /* The last day of a season leads over to the next. */
    const float turn = smoothf(SEASON_DAYS - 0.8f, SEASON_DAYS, (float)(days - floor(days / SEASON_DAYS) * SEASON_DAYS));
    const float mean = lerpf(climate[s][b][0], climate[then][b][0], turn), swing = lerpf(climate[s][b][1], climate[then][b][1], turn);
    const float sun = cosf((day_fraction(time_seconds) - 0.6f) * 2 * PI_F);   /* warmest in the early afternoon */
    const float grey = clampf((w->cloud - 0.2f) * 0.6f, 0, 0.5f), k = w->intensity;
    /* The savanna's rain is a warm one, and its heat wave a few hot hours */
    float t = mean + swing * sun * (1 - grey) - (altitude - usual[b]) * 0.0065f - (b == BIOME_SAVANNA ? 1.5f : 3) * w->rain - 9 * w->snow - 3 * w->dust * maxf(sun, 0);
    if (w->kind == WEATHER_HEAT_WAVE) t += (b == BIOME_DESERT ? 4 : b == BIOME_SAVANNA ? 1.5f : 7) * k * (0.6f + 0.4f * maxf(sun, 0));
    return t;
}
float biome_toxicity(const weather *w, biome b, float altitude) {
    static const float base[BIOME_COUNT] = { 0, 0, 0, 0, 0.35f, 0 };
    /* Marsh gas lies in the hollows and rain washes it down. */
    const float gas = base[b] * (1 - smoothf(4, 30, altitude)) * (1 - 0.4f * w->rain);
    return clampf(gas + 0.45f * w->acid + (b == BIOME_DESERT ? 0.05f * w->dust : 0), 0, 1);
}
float biome_radiation(biome b) {
    static const float base[BIOME_COUNT] = { 0, 0.02f, 0, 0, 0.08f, 0 };
    return base[b];
}
