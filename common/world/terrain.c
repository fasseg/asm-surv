/* Terrain: noise per sample (terrain_rows), then the plan's erosion, rivers, POIs and roads (terrain_finish). */
#include "world/plan.h"
#include <immintrin.h>
#include <stdlib.h>

const char *const biome_names[BIOME_COUNT] = { "Drowned Coast", "Dust Desert", "Dead Forest", "Frozen Highland", "Toxic Marsh", "Dry Savanna" };
const char *const map_names[MAP_COUNT] = { "Five Lands", "Dry Basin" };
const char *const map_ids[MAP_COUNT] = { "region", "dry" };

/* ---- eight-wide gradient noise ---- */
typedef __m256 vf;
typedef __m256i vi;
#define VF(x) _mm256_set1_ps(x)
static inline vf vclamp01(vf v) { return _mm256_min_ps(_mm256_max_ps(v, VF(0)), VF(1)); }
static inline vf vsmooth(float a, float b, vf v) { const vf t = vclamp01((v - VF(a)) * VF(1 / (b - a))); return t * t * (VF(3) - VF(2) * t); }
static inline vf vmix(vf a, vf b, vf t) { return a + (b - a) * t; }
static inline vf vabs(vf v) { return _mm256_andnot_ps(VF(-0.0f), v); }

static inline vf corner(vi ix, vi iz, vf fx, vf fz) {
    vi h = _mm256_xor_si256(ix, iz);
    h = _mm256_mullo_epi32(_mm256_xor_si256(h, _mm256_srli_epi32(h, 15)), _mm256_set1_epi32((int)0x85ebca6b));
    h = _mm256_xor_si256(h, _mm256_srli_epi32(h, 13));
    const vf gx = _mm256_cvtepi32_ps(_mm256_srai_epi32(h, 16)) * VF(1 / 32768.0f);
    const vf gz = _mm256_cvtepi32_ps(_mm256_srai_epi32(_mm256_slli_epi32(h, 16), 16)) * VF(1 / 32768.0f);
    return gx * fx + gz * fz;
}
static inline vf vnoise(vf x, vf z, u32 seed) {
    const vf x0 = _mm256_floor_ps(x), z0 = _mm256_floor_ps(z), fx = x - x0, fz = z - z0;
    const vi kx = _mm256_set1_epi32(0x27d4eb2d), kz = _mm256_set1_epi32(0x165667b1);
    const vi ix = _mm256_add_epi32(_mm256_mullo_epi32(_mm256_cvtps_epi32(x0), kx), _mm256_set1_epi32((int)hash_u32(seed)));
    const vi iz = _mm256_mullo_epi32(_mm256_cvtps_epi32(z0), kz);
    const vi ix1 = _mm256_add_epi32(ix, kx), iz1 = _mm256_add_epi32(iz, kz);
    const vf u = fx * fx * fx * (fx * (fx * VF(6) - VF(15)) + VF(10)), v = fz * fz * fz * (fz * (fz * VF(6) - VF(15)) + VF(10));
    const vf a = vmix(corner(ix, iz, fx, fz), corner(ix1, iz, fx - VF(1), fz), u);
    const vf b = vmix(corner(ix, iz1, fx, fz - VF(1)), corner(ix1, iz1, fx - VF(1), fz - VF(1)), u);
    return vmix(a, b, v) * VF(1.6f);
}
float noise2(float x, float z, u32 seed) { return _mm256_cvtss_f32(vnoise(VF(x), VF(z), seed)); }

static inline vf vfbm(vf x, vf z, float size, int octaves, u32 seed) {
    vf sum = VF(0); float f = 1 / size, a = 1;
    for (int i = 0; i < octaves; i++, f *= 2.03f, a *= 0.5f) sum += vnoise(x * VF(f), z * VF(f), seed + (u32)i * 131) * VF(a);
    return sum;
}
/* Ridges: sharp crests, and rougher where already high. About 0..1. */
static inline vf vridge(vf x, vf z, float size, int octaves, u32 seed) {
    vf sum = VF(0), weight = VF(1); float f = 1 / size, a = 0.58f;
    for (int i = 0; i < octaves; i++, f *= 2.07f, a *= 0.48f) {
        vf n = VF(1) - vabs(vnoise(x * VF(f), z * VF(f), seed + (u32)i * 177)) * VF(1.5f);
        n = _mm256_max_ps(n, VF(0)); n = n * n * weight;
        weight = vclamp01(n * VF(1.8f));
        sum += n * VF(a);
    }
    return sum;
}

/* ---- the shape of the region ---- */
typedef struct region { u32 s; float highland, coast, marsh_x, marsh_z, desert, dune_c, dune_s; world_map map; int gen; dry_land d; } region;
static region region_of(u64 seed, world_map map, int gen) {
    rng r = rng_seed(seed ^ 0x7e44a14ull);
    region g = { .s = rng_u32(&r), .map = map, .gen = gen };
    g.highland = rng_range(&r, 780, 1060); g.coast = rng_range(&r, 1020, 1220);
    g.marsh_x = rng_range(&r, 420, 820); g.marsh_z = rng_range(&r, 420, 760); g.desert = rng_range(&r, 560, 900);
    const float a = rng_range(&r, 0.2f, 1.2f); g.dune_c = cosf(a); g.dune_s = sinf(a);
    if (map != MAP_DRY) return g;
    /* The hills stand on one side, the lake lies a little towards the other, mesas and dunes to the left and right */
    dry_land *l = &g.d;
    const float at = rng_range(&r, 0, 2 * PI_F), c = cosf(at), s = sinf(at), side = rng_f(&r) < 0.5f ? -1.f : 1.f;
    const float back = rng_range(&r, 120, 320), off = rng_range(&r, -260, 260), turn = rng_range(&r, 0, PI_F);
    l->lake_x = -c * back - s * off; l->lake_z = -s * back + c * off; l->lake_r = rng_range(&r, 105, 165); l->lake_k = rng_range(&r, 1, 1.3f);
    l->lake_c = cosf(turn); l->lake_s = sinf(turn); l->plain = rng_range(&r, 620, 780);
    const float far_ = rng_range(&r, 1200, 1340), axis = at + PI_F / 2 + rng_range(&r, -0.3f, 0.3f);
    l->hill_x = c * far_; l->hill_z = s * far_; l->hill_c = cosf(axis); l->hill_s = sinf(axis); l->hill_len = rng_range(&r, 850, 1050); l->hill_top = rng_range(&r, 104, 138);
    const float am = at + side * rng_range(&r, 1.9f, 2.4f), ad = at - side * rng_range(&r, 1.9f, 2.4f), rm = rng_range(&r, 1100, 1250), rd = rng_range(&r, 1150, 1300);
    l->mesa_x = cosf(am) * rm; l->mesa_z = sinf(am) * rm; l->mesa_r = rng_range(&r, 700, 820);
    l->dune_x = cosf(ad) * rd; l->dune_z = sinf(ad) * rd; l->dune_r = rng_range(&r, 620, 760);
    /* Three to five main beds run to the lake: from the hills, from the mesas, and down the middles of the widest gaps
     * that are left between those two and the dunes */
    float way[6] = { atan2f(l->hill_z - l->lake_z, l->hill_x - l->lake_x) + rng_range(&r, -0.12f, 0.12f), atan2f(l->mesa_z - l->lake_z, l->mesa_x - l->lake_x) + rng_range(&r, -0.15f, 0.15f),
                     atan2f(l->dune_z - l->lake_z, l->dune_x - l->lake_x) };
    int ways = 3;
    for (int more = 1 + (int)rng_below(&r, 3); more > 0; more--) {
        float widest = 0, from = 0; const float part = rng_range(&r, 0.4f, 0.6f);
        for (int i = 0; i < ways; i++) {
            float gap = 7;
            for (int j = 0; j < ways; j++) if (j != i) gap = minf(gap, fmodf(way[j] - way[i] + 4 * PI_F, 2 * PI_F));
            if (gap > widest) { widest = gap; from = way[i]; }
        }
        if (widest < 1.4f) break;
        way[ways++] = from + widest * part;
    }
    for (int i = 0; i < ways; i++) if (i != 2) { l->bed_c[l->beds] = cosf(way[i]); l->bed_s[l->beds] = sinf(way[i]); l->bed_far[l->beds] = rng_range(&r, 0.45f, 0.8f); l->beds++; }
    /* A lower back of rock where the bed down the widest gap begins: something to steer by away from the hills */
    float out = rng_range(&r, 1250, 1450); const float lie = way[3] + rng_range(&r, -0.7f, 0.7f);
    while (out > 900 && maxf(fabsf(l->lake_x + cosf(way[3]) * out), fabsf(l->lake_z + sinf(way[3]) * out)) > WORLD_HALF - 620) out -= 40;
    l->ridge_x = l->lake_x + cosf(way[3]) * out; l->ridge_z = l->lake_z + sinf(way[3]) * out; l->ridge_c = cosf(lie); l->ridge_s = sinf(lie);
    l->ridge_len = rng_range(&r, 380, 520); l->ridge_top = rng_range(&r, 52, 72);
    /* One or two pans of pale sand, dead level: in the land between, off everything else and off the main beds */
    for (int tries = 0; tries < 240 && l->flats < 2; tries++) {
        const float where = rng_range(&r, 0, 2 * PI_F), far2 = rng_range(&r, 900, 1650), x = cosf(where) * far2, z = sinf(where) * far2, size = rng_range(&r, 120, 190);
        const float hx = x - l->hill_x, hz = z - l->hill_z, ha = (hx * l->hill_c + hz * l->hill_s) / (l->hill_len + size), hb = (hz * l->hill_c - hx * l->hill_s) / (430 + size);
        const float rx = x - l->ridge_x, rz = z - l->ridge_z, ra = (rx * l->ridge_c + rz * l->ridge_s) / (l->ridge_len + size), rb = (rz * l->ridge_c - rx * l->ridge_s) / (190 + size);
        int room = maxf(fabsf(x), fabsf(z)) < WORLD_HALF - 400 - size && hypotf(x - l->lake_x, z - l->lake_z) > l->plain * 1.3f + 300 + size
                && hypotf(x - l->mesa_x, z - l->mesa_z) > l->mesa_r + size && hypotf(x - l->dune_x, z - l->dune_z) > l->dune_r * 0.95f + size && ha * ha + hb * hb > 1.2f && ra * ra + rb * rb > 1.2f;
        for (int i = 0; i < l->flats; i++) room &= hypotf(x - l->flat_x[i], z - l->flat_z[i]) > 500;
        for (int i = 0; i < l->beds; i++) { const float bx = x - l->lake_x, bz = z - l->lake_z; room &= bx * l->bed_c[i] + bz * l->bed_s[i] < 0 || fabsf(bz * l->bed_c[i] - bx * l->bed_s[i]) > 190 + size; }
        if (!room) continue;
        l->flat_x[l->flats] = x; l->flat_z[l->flats] = z; l->flat_r[l->flats] = size; l->flat_y[l->flats++] = rng_range(&r, 14, 18);
    }
    if (gen < 1) return g;
    /* One more back of rock in the widest room that is left. Drawn last, so the lands lie where they lay without it */
    float room = 0;
    for (int tries = 0; tries < 400; tries++) {
        const float x = rng_range(&r, -1500, 1500), z = rng_range(&r, -1500, 1500), a2 = rng_range(&r, 0, PI_F), len = rng_range(&r, 300, 430);
        const float hx = x - l->hill_x, hz = z - l->hill_z, ha = (hx * l->hill_c + hz * l->hill_s) / (l->hill_len + 300), hb = (hz * l->hill_c - hx * l->hill_s) / (430 + 300);
        const float rx = x - l->ridge_x, rz = z - l->ridge_z, ra = (rx * l->ridge_c + rz * l->ridge_s) / (l->ridge_len + 300), rb = (rz * l->ridge_c - rx * l->ridge_s) / (190 + 300);
        float free_ = minf(ha * ha + hb * hb, ra * ra + rb * rb);
        free_ = minf(free_, hypotf(x - l->lake_x, z - l->lake_z) / (l->plain * 1.3f + 330));
        free_ = minf(free_, minf(hypotf(x - l->mesa_x, z - l->mesa_z) / (l->mesa_r + 280), hypotf(x - l->dune_x, z - l->dune_z) / (l->dune_r * 0.95f + 280)));
        for (int i = 0; i < l->flats; i++) free_ = minf(free_, hypotf(x - l->flat_x[i], z - l->flat_z[i]) / (l->flat_r[i] * 1.5f + 300));
        for (int i = 0; i < l->beds; i++) { const float bx = x - l->lake_x, bz = z - l->lake_z; if (bx * l->bed_c[i] + bz * l->bed_s[i] > 0) free_ = minf(free_, fabsf(bz * l->bed_c[i] - bx * l->bed_s[i]) / 260); }
        if (free_ < 1 || free_ <= room) continue;
        room = free_; l->more = 1;
        l->more_x = x; l->more_z = z; l->more_c = cosf(a2); l->more_s = sinf(a2); l->more_len = len; l->more_top = rng_range(&r, 50, 64);
    }
    return g;
}
dry_land plan_land(u64 seed, int gen) { return region_of(seed, MAP_DRY, gen).d; }

/* Heights and biome weights of eight samples. The plan leaves out `detail`. */
static inline vf shape(const region *g, vf x, vf z, vf w[BIOME_COUNT], int detail) {
    const u32 s = g->s;
    const vf wx = VF(400) * vnoise(x * VF(1 / 1000.f), z * VF(1 / 1000.f), s + 1) + VF(70) * vnoise(x * VF(1 / 260.f), z * VF(1 / 260.f), s + 2);
    const vf wz = VF(400) * vnoise(x * VF(1 / 1000.f), z * VF(1 / 1000.f), s + 3) + VF(70) * vnoise(x * VF(1 / 260.f), z * VF(1 / 260.f), s + 4);
    const vf qx = x + wx, qz = z + wz;

    /* Metres inside each biome's border, then painted in order of priority. */
    const vf dh = -qz - VF(g->highland), dc = qz - VF(g->coast), dd = -qx - VF(g->desert);
    const vf dm = _mm256_min_ps(qx - VF(g->marsh_x), qz - VF(g->marsh_z));
    /* The sea closes the south and east edges. */
    const vf edge = VF(WORLD_HALF) - _mm256_max_ps(z, x);
    const vf land = vsmooth(60, 290, edge + (wx + wz) * VF(0.35f)) * vsmooth(8, 130, edge);
    vf rest = VF(1);
    w[BIOME_HIGHLAND] = vsmooth(-130, 130, dh); rest -= w[BIOME_HIGHLAND];
    w[BIOME_MARSH] = vsmooth(-90, 90, dm) * rest; rest -= w[BIOME_MARSH];
    const vf shore = VF(1) - vsmooth(0.35f, 0.85f, land);
    w[BIOME_COAST] = _mm256_max_ps(vsmooth(-110, 110, dc), shore) * rest; rest -= w[BIOME_COAST];
    w[BIOME_DESERT] = vsmooth(-120, 120, dd) * rest;
    w[BIOME_FOREST] = _mm256_max_ps(rest - w[BIOME_DESERT], VF(0));
    w[BIOME_SAVANNA] = VF(0);

    /* Rolling hills. */
    const vf hills = vfbm(qx, qz, 620, 4, s + 10);
    const vf forest = VF(17) + VF(30) * hills + VF(26) * vridge(x, z, 520, 3, s + 15);
    /* Mountains: a rising base, ridges, and terraces that turn into cliffs. */
    const vf up = vclamp01((dh + VF(100)) * VF(1 / 1000.f));
    vf high = VF(58) + VF(80) * up + VF(165) * vridge(x + wx * VF(0.4f), z + wz * VF(0.4f), 760, 4, s + 20) * (VF(0.35f) + VF(0.65f) * up);
    const vf band = high * VF(1 / 42.f), level = _mm256_floor_ps(band), part = band - level;
    const vf cliffs = vsmooth(-0.05f, 0.3f, vnoise(x * VF(1 / 420.f), z * VF(1 / 420.f), s + 27));
    high = vmix(high, (level + vsmooth(0.42f, 0.85f, part)) * VF(42), cliffs * VF(0.75f));
    /* Desert: dune trains between two-storey mesas. */
    const vf plain = VF(24) + VF(9) * vfbm(qx, qz, 1000, 2, s + 30);
    const vf m = vfbm(x + wx * VF(0.6f), z + wz * VF(0.6f), 640, 3, s + 33) + VF(0.03f) * vnoise(x * VF(1 / 38.f), z * VF(1 / 38.f), s + 39);
    const vf mesa = vsmooth(0.30f, 0.39f, m) * VF(44) + vsmooth(0.52f, 0.58f, m) * VF(30);
    const vf along = (x * VF(g->dune_c) + z * VF(g->dune_s) + VF(75) * vnoise(x * VF(1 / 230.f), z * VF(1 / 230.f), s + 41)) * VF(1 / 88.f);
    const vf saw = along - _mm256_floor_ps(along);         /* long windward side, short lee side */
    const vf crest = _mm256_min_ps(saw * VF(1 / 0.7f), (VF(1) - saw) * VF(1 / 0.3f));
    const vf dunes = crest * crest * (VF(3) - VF(2) * crest) * VF(10) * vsmooth(-0.25f, 0.35f, vnoise(x * VF(1 / 480.f), z * VF(1 / 480.f), s + 43)) * (VF(1) - vsmooth(0.12f, 0.3f, m));
    const vf desert = plain + mesa + dunes;
    /* City: an apron sinking into the sea, with a few drier rises. */
    const vf coast = VF(3.4f) - VF(4.6f) * vclamp01((dc + VF(60)) * VF(1 / 620.f)) + VF(2.4f) * vfbm(x, z, 330, 2, s + 50);
    const vf marsh = VF(0.9f) + VF(2.2f) * vfbm(x + wx * VF(0.3f), z, 150, 3, s + 60);

    vf h = w[0] * coast + w[1] * desert + w[2] * forest + w[3] * high + w[4] * marsh;
    if (detail) {
        const vf fine = vfbm(x, z, 46, 4, s + 70), crag = vridge(x, z, 90, 4, s + 75) - VF(0.4f);
        const vf steep = vsmooth(70, 190, high) * w[BIOME_HIGHLAND];
        h += fine * (w[0] * VF(0.45f) + w[1] * VF(0.3f) + w[2] * VF(1.5f) + w[3] * VF(1.8f) + w[4] * VF(0.6f)) + crag * steep * VF(13);
    }
    return vmix(VF(-15), h, land);
}
/* ---- the dry country ---- */
static inline vi vhash2(vi a, vi b, u32 seed) {
    vi h = _mm256_xor_si256(_mm256_add_epi32(_mm256_mullo_epi32(a, _mm256_set1_epi32(0x27d4eb2d)), _mm256_set1_epi32((int)seed)), _mm256_mullo_epi32(b, _mm256_set1_epi32(0x165667b1)));
    h = _mm256_mullo_epi32(_mm256_xor_si256(h, _mm256_srli_epi32(h, 15)), _mm256_set1_epi32((int)0x85ebca6b));
    h = _mm256_mullo_epi32(_mm256_xor_si256(h, _mm256_srli_epi32(h, 13)), _mm256_set1_epi32((int)0xc2b2ae35));
    return _mm256_xor_si256(h, _mm256_srli_epi32(h, 16));
}
static inline vf vbits(vi h, int shift, int mask) { return _mm256_cvtepi32_ps(_mm256_and_si256(_mm256_srli_epi32(h, shift), _mm256_set1_epi32(mask))) * VF(1 / (float)mask); }
/* Mesas, one group to a square of a grid and all of it well inside the square: between any two groups 80 m stay open,
 * so they wall nothing in. A group is a table of its own size and length, often with a second one grown into its side
 * and sometimes a butte that stands apart. Flat tops at heights of their own, a wall whose foot follows noise, a second
 * storey on the broad ones and scree at the foot. */
#define BUTTE_GRID 440.0f
/* Metres outside an oval: (cx, cz) its middle, (c, s) its long axis, ra and rb half its length and width */
static inline vf oval(vf x, vf z, vf cx, vf cz, vf c, vf s, vf ra, vf rb) {
    const vf dx = x - cx, dz = z - cz, a = dx * c + dz * s, b = dz * c - dx * s, len = _mm256_sqrt_ps(a * a + b * b);
    const vf k = _mm256_sqrt_ps(a * a / (ra * ra) + b * b / (rb * rb));
    return len - _mm256_blendv_ps(len / k, rb, _mm256_cmp_ps(k, VF(1e-3f), _CMP_LT_OQ));
}
static inline vf buttes(const region *g, vf x, vf z, vf h) {
    const dry_land *l = &g->d;
    /* every other row half a square aside: no rows and columns of mesas */
    const vi cj = _mm256_cvtps_epi32(_mm256_floor_ps(z * VF(1 / BUTTE_GRID))); const vf aside = _mm256_cvtepi32_ps(_mm256_and_si256(cj, _mm256_set1_epi32(1))) * VF(0.5f);
    const vi ci = _mm256_cvtps_epi32(_mm256_floor_ps(x * VF(1 / BUTTE_GRID) - aside));
    const vf ox = (_mm256_cvtepi32_ps(ci) + aside + VF(0.5f)) * VF(BUTTE_GRID), oz = (_mm256_cvtepi32_ps(cj) + VF(0.5f)) * VF(BUTTE_GRID);
    const vi k = vhash2(ci, cj, g->s + 35), k2 = vhash2(ci, cj, g->s + 45), k3 = vhash2(ci, cj, g->s + 46), k4 = vhash2(ci, cj, g->s + 47);
    /* In mesa country, off the plain, the hills and the rim */
    const vf ax = ox - VF(l->mesa_x), az = oz - VF(l->mesa_z), bx = ox - VF(l->lake_x), bz = oz - VF(l->lake_z), ex = ox - VF(l->hill_x), ez = oz - VF(l->hill_z);
    const vf along = (ex * VF(l->hill_c) + ez * VF(l->hill_s)) * VF(1 / l->hill_len), across = (ez * VF(l->hill_c) - ex * VF(l->hill_s)) * VF(1 / 430.f);
    vf there = _mm256_and_ps(_mm256_cmp_ps(ax * ax + az * az, VF(l->mesa_r * l->mesa_r * 0.9f), _CMP_LT_OQ), _mm256_cmp_ps(vbits(k, 28, 15), VF(0.9f), _CMP_LT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(bx * bx + bz * bz, VF((l->plain * 1.15f + 150) * (l->plain * 1.15f + 150)), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(_mm256_max_ps(vabs(ox), vabs(oz)), VF(WORLD_HALF - 270), _CMP_LT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(along * along + across * across, VF(1.5f * 1.5f), _CMP_GT_OQ));
    if (!_mm256_movemask_ps(there)) return h;
    /* The foot of a wall wanders in and out by up to 12 m, in bays and noses of 30 to 50 m, and never by more than 0.94 m
     * to the metre (vnoise is no steeper than 3.6 to its unit): seen from its middle an outline is crossed once in every
     * direction, so a table has no hole. As a share of the radius the long tables could have one, and that is a pit. */
    const vf wander = VF(2.5f) * _mm256_max_ps(_mm256_min_ps(vnoise(x * VF(1 / 180.f), z * VF(1 / 180.f), g->s + 49), VF(1)), VF(-1))
                    + VF(5.5f) * _mm256_max_ps(_mm256_min_ps(vnoise(x * VF(1 / 50.f), z * VF(1 / 50.f), g->s + 36), VF(1)), VF(-1))
                    + VF(4.2f) * _mm256_max_ps(_mm256_min_ps(vnoise(x * VF(1 / 30.f), z * VF(1 / 30.f), g->s + 48), VF(1)), VF(-1));
    const vf qx = x - ox, qz = z - oz, edge = _mm256_sqrt_ps(qx * qx + qz * qz) - VF(BUTTE_GRID / 2 - 40);     /* where the square's own ground ends */
    /* The table: round or up to 340 m long */
    const vf ux = vbits(k, 0, 255) - VF(0.503f), uz = vbits(k, 8, 255) - VF(0.497f), ul = _mm256_sqrt_ps(ux * ux + uz * uz), c = ux / ul, s = uz / ul;
    const vf rb = VF(38) + VF(62) * vbits(k, 16, 255), stretch = vbits(k2, 0, 255), ra = _mm256_min_ps(rb * (VF(1) + VF(1.8f) * stretch * stretch), VF(170));
    const vf top = VF(54) + VF(14) * vbits(k, 24, 15), loose = _mm256_max_ps(VF(160) - ra, VF(0)) * VF(1.1f);       /* a long one keeps to the middle */
    const vf mx = ox + (vbits(k2, 8, 255) - VF(0.5f)) * loose, mz = oz + (vbits(k2, 16, 255) - VF(0.5f)) * loose;
    const vf less = _mm256_min_ps(rb * VF(1 / 60.f), VF(1)) * wander;        /* a small one wanders less. The second table as the first: they cross twice */
    const vf d1 = _mm256_max_ps(oval(x, z, mx, mz, c, s, ra, rb) - less, edge);
    /* A second one grown into its long side, a little lower or higher */
    const vf out2 = (VF(0.8f) + VF(0.25f) * vbits(k4, 16, 15)) * rb * (vbits(k4, 20, 1) * VF(2) - VF(1)), slip = (vbits(k4, 0, 255) - VF(0.5f)) * VF(1.2f) * ra;
    const vf r2 = rb * (VF(0.5f) + VF(0.35f) * vbits(k4, 8, 255)), top2 = _mm256_max_ps(top + VF(3) - VF(10) * vbits(k2, 24, 15), VF(50));
    /* Neither it nor the butte where the edge of the square would cut them */
    const vf ax2 = mx - s * out2 + c * slip, az2 = mz + c * out2 + s * slip, far2 = _mm256_sqrt_ps((ax2 - ox) * (ax2 - ox) + (az2 - oz) * (az2 - oz)) + r2 * VF(1.35f) + VF(19);
    const vf has2 = _mm256_and_ps(_mm256_and_ps(there, _mm256_cmp_ps(vbits(k2, 28, 15), VF(0.6f), _CMP_LT_OQ)), _mm256_cmp_ps(far2, VF(BUTTE_GRID / 2 - 40), _CMP_LT_OQ));
    const vf vx = vbits(k3, 0, 255) - VF(0.503f), vz = vbits(k3, 8, 255) - VF(0.497f), vl = _mm256_sqrt_ps(vx * vx + vz * vz), ec = vx / vl, es = vz / vl;
    const vf d2 = _mm256_blendv_ps(VF(1e9f), _mm256_max_ps(oval(x, z, ax2, az2, ec, es, r2 * VF(1.35f), r2) - less, edge), has2);
    /* A butte apart, 60 to 100 m off the table's wall: at least 20 m stay between them */
    const vf ca = (ec * c + es * s) / ra, cb = (es * c - ec * s) / rb, r3 = VF(18) + VF(20) * vbits(k3, 16, 255);
    const vf off = VF(1) / _mm256_sqrt_ps(ca * ca + cb * cb) + VF(60) + VF(40) * vbits(k3, 24, 15) + r3, top3 = _mm256_max_ps(top + VF(2) - VF(12) * vbits(k4, 24, 15), VF(46));
    const vf bx3 = mx + ec * off - ox, bz3 = mz + es * off - oz, back = _mm256_blendv_ps(VF(1), VF(-1), _mm256_cmp_ps(_mm256_sqrt_ps(bx3 * bx3 + bz3 * bz3) + r3 + VF(16), VF(BUTTE_GRID / 2 - 40), _CMP_GE_OQ));
    const vf ax3 = mx + ec * off * back, az3 = mz + es * off * back, far3 = _mm256_sqrt_ps((ax3 - ox) * (ax3 - ox) + (az3 - oz) * (az3 - oz)) + r3 + VF(16);
    const vf has3 = _mm256_and_ps(_mm256_and_ps(there, _mm256_cmp_ps(vbits(k3, 28, 15), VF(0.55f), _CMP_LT_OQ)), _mm256_cmp_ps(far3, VF(BUTTE_GRID / 2 - 40), _CMP_LT_OQ));
    const vf d3 = _mm256_blendv_ps(VF(1e9f), _mm256_max_ps(oval(x, z, ax3, az3, c, s, r3, r3) - r3 * VF(1 / 60.f) * wander, edge), has3);
    const vf base = h + _mm256_and_ps(there, VF(1) - vsmooth(0, 40, _mm256_min_ps(d1, _mm256_min_ps(d2, d3)))) * VF(6);
    const vf upper = _mm256_and_ps(_mm256_and_ps(there, _mm256_cmp_ps(rb, VF(66), _CMP_GT_OQ)), vsmooth(0, 12, VF(0) - d1 - rb * VF(0.45f)));
    vf out = vmix(base, top, _mm256_and_ps(there, vsmooth(0, 13, VF(0) - d1))) + upper * VF(24);
    out = _mm256_max_ps(out, vmix(base, top2, _mm256_and_ps(has2, vsmooth(0, 13, VF(0) - d2))));
    return _mm256_max_ps(out, vmix(base, top3, _mm256_and_ps(has3, vsmooth(0, 13, VF(0) - d3))));
}
/* Koppies: heaps of rock a few houses high, two to five in a group, out on the land between: something to steer by.
 * A group to a square at most, well inside it. Gen 1 has three such grids across each other, and larger heaps: 14 to 47 m
 * the ones in the middle. `offset`: how far this grid is shifted */
typedef struct koppie_kind { float grid, stray, share, around, spread, big, big_more, small, small_more, steep, steep_more; u32 seed; float offset; } koppie_kind;
static const koppie_kind koppies_old = { 640, 0.3f, 0.7f, 215, 210, 38, 42, 16, 36, 0.22f, 0.14f, 0, 0 };
#define KOPPIES_NEW(seed, offset) { 700, 0.2f, 0.95f, 278, 270, 52, 60, 24, 40, 0.28f, 0.14f, seed, offset }
static const koppie_kind koppies_new[3] = { KOPPIES_NEW(0, 0), KOPPIES_NEW(400, 233), KOPPIES_NEW(800, 467) };
/* Not inline: four copies of it were too much for the compiler, which then left the noise in all of shape_dry as calls */
__attribute__((noinline)) static vf koppies(const region *g, vf x0, vf z0, const koppie_kind *kind) {
    const dry_land *l = &g->d;
    const vf x = x0 + VF(kind->offset), z = z0 + VF(kind->offset);
    const vf gx = _mm256_floor_ps(x * VF(1 / kind->grid)), gz = _mm256_floor_ps(z * VF(1 / kind->grid));
    const vi ci = _mm256_cvtps_epi32(gx), cj = _mm256_cvtps_epi32(gz), k = vhash2(ci, cj, g->s + 37 + kind->seed);
    const vf mx = (gx + VF(0.5f) + (vbits(k, 0, 255) - VF(0.5f)) * VF(kind->stray)) * VF(kind->grid), mz = (gz + VF(0.5f) + (vbits(k, 8, 255) - VF(0.5f)) * VF(kind->stray)) * VF(kind->grid);
    const vf wx = mx - VF(kind->offset), wz = mz - VF(kind->offset);     /* where that is in the world */
    const vf ax = wx - VF(l->mesa_x), az = wz - VF(l->mesa_z), bx = wx - VF(l->lake_x), bz = wz - VF(l->lake_z), ux = wx - VF(l->dune_x), uz = wz - VF(l->dune_z), ex = wx - VF(l->hill_x), ez = wz - VF(l->hill_z);
    const vf along = (ex * VF(l->hill_c) + ez * VF(l->hill_s)) * VF(1 / l->hill_len), across = (ez * VF(l->hill_c) - ex * VF(l->hill_s)) * VF(1 / 430.f);
    const vf rx = wx - VF(l->ridge_x), rz = wz - VF(l->ridge_z), ra = (rx * VF(l->ridge_c) + rz * VF(l->ridge_s)) * VF(1 / l->ridge_len), rb = (rz * VF(l->ridge_c) - rx * VF(l->ridge_s)) * VF(1 / 190.f);
    const vf qx = x - mx, qz = z - mz;
    vf there = _mm256_and_ps(_mm256_cmp_ps(vbits(k, 28, 15), VF(kind->share), _CMP_LT_OQ), _mm256_cmp_ps(qx * qx + qz * qz, VF(kind->around * kind->around), _CMP_LT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(ax * ax + az * az, VF(l->mesa_r * l->mesa_r), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(bx * bx + bz * bz, VF((l->plain * 1.15f + kind->around - 75) * (l->plain * 1.15f + kind->around - 75)), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(ux * ux + uz * uz, VF(l->dune_r * l->dune_r * 0.75f), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(along * along + across * across, VF(1.2f * 1.2f), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(ra * ra + rb * rb, VF(1.5f * 1.5f), _CMP_GT_OQ));
    there = _mm256_and_ps(there, _mm256_cmp_ps(_mm256_max_ps(vabs(wx), vabs(wz)), VF(WORLD_HALF - 85 - kind->around), _CMP_LT_OQ));
    if (l->more) {
        const vf ox = wx - VF(l->more_x), oz = wz - VF(l->more_z), oa = (ox * VF(l->more_c) + oz * VF(l->more_s)) * VF(1 / (l->more_len + 120)), ob = (oz * VF(l->more_c) - ox * VF(l->more_s)) * VF(1 / 330.f);
        there = _mm256_and_ps(there, _mm256_cmp_ps(oa * oa + ob * ob, VF(1), _CMP_GT_OQ));
    }
    for (int i = 0; i < l->flats; i++) { const vf fx = wx - VF(l->flat_x[i]), fz = wz - VF(l->flat_z[i]); there = _mm256_and_ps(there, _mm256_cmp_ps(fx * fx + fz * fz, VF((l->flat_r[i] * 1.5f + kind->around + 15) * (l->flat_r[i] * 1.5f + kind->around + 15)), _CMP_GT_OQ)); }
    if (!_mm256_movemask_ps(there)) return VF(0);
    const vf ragged = VF(1) + VF(0.25f) * _mm256_max_ps(_mm256_min_ps(vnoise(x * VF(1 / 60.f), z * VF(1 / 60.f), g->s + 38), VF(1)), VF(-1));
    vf heap = VF(0);
    for (int n = 0; n < 5; n++) {       /* the first is the large one in the middle, the others lie around it */
        const vi o = vhash2(ci, cj, g->s + 50 + kind->seed + (u32)n); const vf size = vbits(o, 16, 255);
        const vf r = n ? VF(kind->small) + VF(kind->small_more) * size * size : VF(kind->big) + VF(kind->big_more) * size, tall = r * (VF(kind->steep) + VF(kind->steep_more) * vbits(o, 24, 15));
        const vf dx = qx - (vbits(o, 0, 255) - VF(0.5f)) * VF(n ? kind->spread : 0), dz = qz - (vbits(o, 8, 255) - VF(0.5f)) * VF(n ? kind->spread : 0);
        const vf dome = tall * vsmooth(0, 1, VF(1) - _mm256_sqrt_ps(dx * dx + dz * dz) / (r * ragged));
        heap = _mm256_max_ps(heap, n < 2 ? dome : _mm256_and_ps(dome, _mm256_cmp_ps(VF((float)n - 1.5f), vbits(k, 16, 3) * VF(3), _CMP_LT_OQ)));
    }
    return _mm256_and_ps(there, heap * (VF(0.8f) + VF(0.2f) * vridge(x, z, 70, 2, g->s + 39)));
}
/* Heights of eight samples of the dry country, and in `w` their weights of its lands (ZONE_). See dry_land. */
static inline vf shape_dry(const region *g, vf x, vf z, vf w[BIOME_COUNT], int detail) {
    const u32 s = g->s; const dry_land *l = &g->d;
    const vf wx = VF(400) * vnoise(x * VF(1 / 1000.f), z * VF(1 / 1000.f), s + 1) + VF(70) * vnoise(x * VF(1 / 260.f), z * VF(1 / 260.f), s + 2);
    const vf wz = VF(400) * vnoise(x * VF(1 / 1000.f), z * VF(1 / 1000.f), s + 3) + VF(70) * vnoise(x * VF(1 / 260.f), z * VF(1 / 260.f), s + 4);
    const vf qx = x + wx * VF(0.35f), qz = z + wz * VF(0.35f);
    /* The lake, 1 at its shore, and the plain around it: low, 1 to 6 m above the water */
    const vf lx = x - VF(l->lake_x), lz = z - VF(l->lake_z), la = lx * VF(l->lake_c) + lz * VF(l->lake_s), lb = lz * VF(l->lake_c) - lx * VF(l->lake_s);
    const vf d = _mm256_sqrt_ps(la * la * VF(1 / (l->lake_k * l->lake_k)) + lb * lb * VF(l->lake_k * l->lake_k)) * VF(1 / l->lake_r) * (VF(1) + VF(0.2f) * vnoise(x * VF(1 / 90.f), z * VF(1 / 90.f), s + 91));
    const vf far_ = _mm256_sqrt_ps(lx * lx + lz * lz);
    /* It reaches out in a lobe along each main bed, and between them bays of dry ground reach in */
    vf lobe = VF(0);
    for (int i = 0; i < l->beds; i++) {     /* a smooth maximum: where two lobes meet a sharp one leaves a crease, a ruler's line from the lake */
        const vf one = VF(l->bed_far[i]) * vsmooth(0.7f, 0.985f, (lx * VF(l->bed_c[i]) + lz * VF(l->bed_s[i])) / _mm256_max_ps(far_, VF(1)));
        const vf f = vclamp01(VF(0.5f) + (one - lobe) * VF(0.5f / 0.3f));
        lobe = vmix(lobe, one, f) + VF(0.3f) * f * (VF(1) - f);
    }
    const vf reach = VF(l->plain) * (VF(0.62f) + lobe + VF(0.2f) * vnoise(x * VF(1 / 640.f), z * VF(1 / 640.f), s + 92) + VF(0.08f) * vnoise(x * VF(1 / 200.f), z * VF(1 / 200.f), s + 93));
    const vf rise = vsmooth(0, 380, far_ - _mm256_max_ps(reach, VF(l->lake_r * 1.45f + 190)));
    const vf low = VF(1.5f) + VF(4) * vsmooth(-0.7f, 0.7f, vfbm(qx, qz, 520, 2, s + 30)) + VF(0.5f) * vnoise(x * VF(1 / 110.f), z * VF(1 / 110.f), s + 31);
    /* Beyond it the land rises to 15 to 40 m, and a little more the further from the lake: water finds its way there */
    vf mid = VF(14) + VF(16) * vsmooth(-0.8f, 0.8f, vfbm(qx, qz, 900, 2, s + 32)) + VF(4) * vfbm(x + wx * VF(0.3f), z + wz * VF(0.3f), 300, 3, s + 24)
           + VF(0.007f) * _mm256_max_ps(far_ - VF(l->plain), VF(0));
    /* Gen 1: downs of 10 to 30 m on it. They only add, so that all low ground stays the plain's */
    if (g->gen >= 1) mid += rise * VF(36) * vsmooth(-0.2f, 1.05f, vfbm(x + wx * VF(0.3f), z + wz * VF(0.3f), 400, 3, s + 25));
    /* Shallow dry valleys wind through it, and here and there lies a pan of pale sand, dead level */
    mid -= VF(4.5f) * vsmooth(0.8f, 0.97f, VF(1) - vabs(vnoise(qx * VF(1 / 560.f), qz * VF(1 / 560.f), s + 95)));
    vf pale = VF(0);
    for (int i = 0; i < l->flats; i++) {
        const vf fx = x - VF(l->flat_x[i]), fz = z - VF(l->flat_z[i]);
        const vf f = VF(1) - vsmooth(0.5f, 1.5f, _mm256_sqrt_ps(fx * fx + fz * fz) * VF(1 / l->flat_r[i]) * (VF(1) + VF(0.3f) * vnoise(x * VF(1 / 210.f), z * VF(1 / 210.f), s + 94) + VF(0.1f) * vnoise(x * VF(1 / 70.f), z * VF(1 / 70.f), s + 96)));
        mid = vmix(mid, VF(l->flat_y[i]), f); pale = _mm256_max_ps(pale, f);
    }
    /* The range: a long back with crests on it */
    const vf hx = x + wx * VF(0.25f) - VF(l->hill_x), hz = z + wz * VF(0.25f) - VF(l->hill_z);
    const vf along = (hx * VF(l->hill_c) + hz * VF(l->hill_s)) * VF(1 / l->hill_len), across = (hz * VF(l->hill_c) - hx * VF(l->hill_s)) * VF(1 / 430.f);
    const vf range = VF(1) - vsmooth(0.12f, 1, _mm256_sqrt_ps(along * along + across * across));
    const vf hills = range * (VF(l->hill_top) - mid) * (VF(0.5f) + VF(0.5f) * vridge(x + wx * VF(0.4f), z + wz * VF(0.4f), 560, 4, s + 20));
    /* And the lower back on another side */
    const vf rx = x + wx * VF(0.25f) - VF(l->ridge_x), rz = z + wz * VF(0.25f) - VF(l->ridge_z);
    const vf ra = (rx * VF(l->ridge_c) + rz * VF(l->ridge_s)) * VF(1 / l->ridge_len), rb = (rz * VF(l->ridge_c) - rx * VF(l->ridge_s)) * VF(1 / 190.f);
    const vf spur = VF(1) - vsmooth(0.1f, 1, _mm256_sqrt_ps(ra * ra + rb * rb));
    vf rocky = _mm256_max_ps(range, spur);
    vf ridge = spur * _mm256_max_ps(VF(l->ridge_top) - mid, VF(0)) * (VF(0.45f) + VF(0.55f) * vridge(x + wx * VF(0.4f), z + wz * VF(0.4f), 330, 3, s + 21));
    if (l->more) {
        const vf ox = x + wx * VF(0.25f) - VF(l->more_x), oz = z + wz * VF(0.25f) - VF(l->more_z);
        const vf oa = (ox * VF(l->more_c) + oz * VF(l->more_s)) * VF(1 / l->more_len), ob = (oz * VF(l->more_c) - ox * VF(l->more_s)) * VF(1 / 190.f);
        const vf third = VF(1) - vsmooth(0.1f, 1, _mm256_sqrt_ps(oa * oa + ob * ob));
        ridge = _mm256_max_ps(ridge, third * _mm256_max_ps(VF(l->more_top) - mid, VF(0)) * (VF(0.45f) + VF(0.55f) * vridge(x + wx * VF(0.4f), z + wz * VF(0.4f), 330, 3, s + 23)));
        rocky = _mm256_max_ps(rocky, third);
    }
    /* The dune field lies lower: trains of dunes, a long windward side and a short lee side */
    const vf ux = qx - VF(l->dune_x), uz = qz - VF(l->dune_z);
    const vf sand = VF(1) - vsmooth(0.62f, 1, _mm256_sqrt_ps(ux * ux + uz * uz) * VF(1 / l->dune_r));
    const vf run = (x * VF(g->dune_c) + z * VF(g->dune_s) + VF(75) * vnoise(x * VF(1 / 230.f), z * VF(1 / 230.f), s + 41)) * VF(1 / 88.f);
    const vf saw = run - _mm256_floor_ps(run), crest = _mm256_min_ps(saw * VF(1 / 0.7f), (VF(1) - saw) * VF(1 / 0.3f));
    const vf dunes = crest * crest * (VF(3) - VF(2) * crest) * VF(10) * vsmooth(-0.45f, 0.25f, vnoise(x * VF(1 / 480.f), z * VF(1 / 480.f), s + 43)) * sand;
    vf h = vmix(low, vmix(mid, VF(14), sand * VF(0.8f)) + hills + ridge + dunes, rise);
    /* Mesa country */
    const vf mx = qx - VF(l->mesa_x), mz = qz - VF(l->mesa_z), mesa = VF(1) - vsmooth(0.8f, 1.05f, _mm256_sqrt_ps(mx * mx + mz * mz) * VF(1 / l->mesa_r));
    const vf ox = x - VF(l->mesa_x), oz = z - VF(l->mesa_z);
    if (_mm256_movemask_ps(_mm256_cmp_ps(ox * ox + oz * oz, VF((l->mesa_r + 420) * (l->mesa_r + 420)), _CMP_LT_OQ))) h = buttes(g, x, z, h);
    h += g->gen < 1 ? koppies(g, x, z, &koppies_old) : _mm256_max_ps(_mm256_max_ps(koppies(g, x, z, koppies_new), koppies(g, x, z, koppies_new + 1)), koppies(g, x, z, koppies_new + 2));
    if (detail) h += vfbm(x, z, 46, 4, s + 70) * (VF(0.3f) + VF(1.3f) * rocky * rise) + (vridge(x, z, 90, 4, s + 75) - VF(0.4f)) * rocky * rise * VF(7);
    vf rest = rise;
    w[ZONE_PLAIN] = VF(1) - rise;
    w[ZONE_HILLS] = rocky * rest; rest -= w[ZONE_HILLS];
    w[ZONE_MESA] = mesa * rest; rest -= w[ZONE_MESA];
    w[ZONE_SPARE] = pale * rest; rest -= w[ZONE_SPARE];
    w[ZONE_DUNES] = sand * rest; w[ZONE_BETWEEN] = _mm256_max_ps(rest - w[ZONE_DUNES], VF(0));
    /* The lake's bowl, and a smooth minimum with the land around it */
    const vf bowl = VF(-4.5f) + VF(4.5f) * d * d, f = vclamp01(VF(0.5f) + (h - bowl) * VF(0.5f / 2));
    return vmix(h, bowl, f) - VF(2) * f * (VF(1) - f);
}
static inline vf shape_of(const region *g, vf x, vf z, vf w[BIOME_COUNT], int detail) { return g->map == MAP_DRY ? shape_dry(g, x, z, w, detail) : shape(g, x, z, w, detail); }
static inline vi heaviest(const vf w[BIOME_COUNT], vf *best) {
    *best = w[0]; vi b = _mm256_setzero_si256();
    for (int i = 1; i < BIOME_COUNT; i++) {
        const vf m = _mm256_cmp_ps(w[i], *best, _CMP_GT_OQ);
        b = _mm256_blendv_epi8(b, _mm256_set1_epi32(i), _mm256_castps_si256(m)); *best = _mm256_max_ps(w[i], *best);
    }
    return b;
}

void plan_macro(u64 seed, world_map map, int gen, float *height, u8 *biome_out, u8 *purity, u8 *zone) {
    const region g = region_of(seed, map, gen);
    const vf step = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
    for (int z = 0; z < PLAN_N; z++) for (int x = 0; x < PLAN_N; x += 8) {
        vf w[BIOME_COUNT], best; float h[8]; int b[8]; float p[8];
        _mm256_storeu_ps(h, shape_of(&g, (VF((float)x) + step) * VF(PLAN_STEP) - VF(WORLD_HALF), VF((float)z * PLAN_STEP - WORLD_HALF), w, 0));
        _mm256_storeu_si256((vi *)b, heaviest(w, &best)); _mm256_storeu_ps(p, best);
        for (int i = 0; i < 8 && x + i < PLAN_N; i++) {
            const int c = z * PLAN_N + x + i;
            height[c] = h[i]; biome_out[c] = (u8)b[i]; purity[c] = (u8)(p[i] * 255);
            if (map == MAP_DRY) { zone[c] = (u8)b[i]; biome_out[c] = BIOME_SAVANNA; purity[c] = 255; }   /* its weights are of lands */
        }
    }
}

/* Until terrain_finish, splat carries the biome weights in 6-bit fields. Five fit: the savanna's is what is left of 1,
 * and it only grows on maps that say so (paint). The dry country is all savanna and keeps its lands' weights there. */
enum { PACKED_BIOMES = BIOME_SAVANNA };
static_assert(PACKED_BIOMES * 6 <= 32 && BIOME_COUNT == PACKED_BIOMES + 1);
void terrain_rows(terrain *t, u64 seed, world_map map, int gen, int row0, int row1) {
    if (row0 <= 0) { t->seed = seed; t->map = (u8)map; t->gen = (u8)gen; }
    const region g = region_of(seed, map, gen);
    const vf step = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
    for (int z = maxi(row0, 0); z < mini(row1, TERRAIN_N); z++) {
        const vf wz = VF((float)z * TERRAIN_STEP - WORLD_HALF);
        for (int x = 0; x < TERRAIN_N; x += 8) {
            vf w[BIOME_COUNT], best;
            const vf h = shape_of(&g, (VF((float)x) + step) * VF(TERRAIN_STEP) - VF(WORLD_HALF), wz, w, 1);
            const vi b = map == MAP_DRY ? _mm256_set1_epi32(BIOME_SAVANNA) : heaviest(w, &best);
            vi pack = _mm256_setzero_si256();
            for (int i = 0; i < PACKED_BIOMES; i++) pack = _mm256_or_si256(pack, _mm256_slli_epi32(_mm256_cvtps_epi32(w[i] * VF(63)), 6 * i));
            const int c = z * TERRAIN_N + x, n = mini(8, TERRAIN_N - x);
            float hs[8]; u32 ps[8]; int bs[8];
            _mm256_storeu_ps(hs, h); _mm256_storeu_si256((vi *)ps, pack); _mm256_storeu_si256((vi *)bs, b);
            memcpy(t->height + c, hs, (size_t)n * 4); memcpy(t->splat + c, ps, (size_t)n * 4);
            for (int i = 0; i < n; i++) t->biome[c + i] = (u8)bs[i];
        }
    }
}

/* ---- finishing ---- */
/* Adds what the plan changed, through a smooth (B-spline) enlargement. */
static void add_plan(terrain *t, const world_plan *p) {
    enum { RATIO = 8 };
    float *delta = malloc(sizeof(float) * PLAN_CELLS), w[RATIO][4];
    for (int i = 0; i < PLAN_CELLS; i++) delta[i] = p->h[i] - p->macro[i];
    for (int i = 0; i < RATIO; i++) {
        const float f = (float)i / RATIO, g = 1 - f;
        w[i][0] = g * g * g / 6; w[i][1] = (3 * f * f * f - 6 * f * f + 4) / 6; w[i][2] = (3 * g * g * g - 6 * g * g + 4) / 6; w[i][3] = f * f * f / 6;
    }
    for (int z = 0; z < TERRAIN_N; z++) {
        float line[PLAN_N + 3];                       /* column i holds plan column i - 1, clamped */
        const float *wz = w[z % RATIO];
        for (int x = 0; x < PLAN_N + 3; x++) {
            const int cx = clampi(x - 1, 0, PLAN_N - 1); line[x] = 0;
            for (int k = 0; k < 4; k++) line[x] += wz[k] * delta[clampi(z / RATIO - 1 + k, 0, PLAN_N - 1) * PLAN_N + cx];
        }
        float *h = t->height + z * TERRAIN_N;
        for (int x = 0; x < TERRAIN_N; x++) {
            const float *wx = w[x % RATIO], *l = line + x / RATIO;
            h[x] += wx[0] * l[0] + wx[1] * l[1] + wx[2] * l[2] + wx[3] * l[3];
        }
    }
    free(delta);
}

/* Rain drops that carve gullies on slopes and leave fans below them. */
static void droplets(terrain *t, int count) {
    rng r = rng_seed(t->seed ^ 0xd209ull);
    float *h = t->height;
    for (int d = 0; d < count; d++) {
        float x = rng_range(&r, 8, TERRAIN_N - 9), z = rng_range(&r, 8, TERRAIN_N - 9), dx = 0, dz = 0, speed = 1, water = 1, load = 0;
        const int b = t->biome[(int)z * TERRAIN_N + (int)x];
        if (b != BIOME_FOREST && b != BIOME_HIGHLAND) continue;     /* dunes are the wind's work */
        for (int step = 0; step < 40; step++) {
            const int ix = (int)x, iz = (int)z; const float fx = x - (float)ix, fz = z - (float)iz;
            float *c = h + iz * TERRAIN_N + ix;
            const float a = c[0], e = c[1], s = c[TERRAIN_N], q = c[TERRAIN_N + 1];
            const float gx = (e - a) * (1 - fz) + (q - s) * fz, gz = (s - a) * (1 - fx) + (q - e) * fx;
            const float here = (a * (1 - fx) + e * fx) * (1 - fz) + (s * (1 - fx) + q * fx) * fz;
            dx = dx * 0.25f - gx * 0.75f; dz = dz * 0.25f - gz * 0.75f;
            const float l = sqrtf(dx * dx + dz * dz);
            if (l < 1e-5f || here < 0.5f) break;
            dx /= l; dz /= l; x += dx; z += dz;
            if (x < 4 || z < 4 || x > TERRAIN_N - 6 || z > TERRAIN_N - 6) break;
            const int jx = (int)x, jz = (int)z; const float ux = x - (float)jx, uz = z - (float)jz; const float *n = h + jz * TERRAIN_N + jx;
            const float next = (n[0] * (1 - ux) + n[1] * ux) * (1 - uz) + (n[TERRAIN_N] * (1 - ux) + n[TERRAIN_N + 1] * ux) * uz, drop = here - next;
            const float room = maxf(drop, 0.02f) * speed * water * 2.2f;
            float change;                              /* what the ground gains here */
            if (drop < 0) change = minf(load, -drop);
            else if (load > room) change = (load - room) * 0.25f;
            else change = -minf((room - load) * 0.25f, drop * 0.6f);
            load -= change;
            if (change > 0) {
                c[0] += change * (1 - fx) * (1 - fz); c[1] += change * fx * (1 - fz);
                c[TERRAIN_N] += change * (1 - fx) * fz; c[TERRAIN_N + 1] += change * fx * fz;
            } else {                                   /* wider than one sample, or it digs needles */
                static const float k[4] = { 1 / 16.f, 3 / 16.f, 3 / 16.f, 1 / 16.f };
                for (int j = 0; j < 4; j++) { float *o = c + (j - 1) * TERRAIN_N - 1; for (int i = 0; i < 4; i++) o[i] += change * k[i] * k[j] * 4; }
            }
            speed = sqrtf(clampf(speed * speed + drop * 2, 0.05f, 16)); water *= 0.97f;
        }
    }
}

typedef struct span { int x0, x1, z0, z1; } span;
static span span_of(float x0, float x1, float z0, float z1) {
    return (span){ clampi((int)ceilf((x0 + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 1), clampi((int)floorf((x1 + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 1),
                   clampi((int)ceilf((z0 + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 1), clampi((int)floorf((z1 + WORLD_HALF) / TERRAIN_STEP), 0, TERRAIN_N - 1) };
}
#define SAMPLE_POS(i) ((float)(i) * TERRAIN_STEP - WORLD_HALF)

/* `near` keeps the closest path distance per sample and `value` what the path wants there. */
typedef struct strokes { float *near, *value; } strokes;
static span stroke(strokes *s, const path_point *p, int count, float reach) {
    span all = { TERRAIN_N, 0, TERRAIN_N, 0 };
    for (int i = 0; i + 1 < count; i++) {
        const path_point *a = p + i, *b = p + i + 1;
        const float far_ = reach + maxf(a->w, b->w);
        const span q = span_of(minf(a->x, b->x) - far_, maxf(a->x, b->x) + far_, minf(a->z, b->z) - far_, maxf(a->z, b->z) + far_);
        all = (span){ mini(all.x0, q.x0), maxi(all.x1, q.x1), mini(all.z0, q.z0), maxi(all.z1, q.z1) };
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            float f; const float d = maxf(segment_distance(SAMPLE_POS(x), SAMPLE_POS(z), a, b, &f) - lerpf(a->w, b->w, f), 0);
            const int c = z * TERRAIN_N + x;
            if (d < s->near[c]) { s->near[c] = d; s->value[c] = lerpf(a->y, b->y, f); }
        }
    }
    return all;
}
static void stroke_clear(strokes *s, span q) { for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) s->near[z * TERRAIN_N + x] = 1e9f; }
/* As stroke, but `value` is what all the pieces near by want, the nearer the more: no step where the nearest one changes,
 * as it does inside every bend. `sum` is zero before and after; soft_end turns the sums into values. */
static span stroke_soft(strokes *s, float *sum, const path_point *p, int count, float reach) {
    span all = { TERRAIN_N, 0, TERRAIN_N, 0 };
    for (int i = 0; i + 1 < count; i++) {
        const path_point *a = p + i, *b = p + i + 1;
        const float far_ = reach + maxf(a->w, b->w);
        const span q = span_of(minf(a->x, b->x) - far_, maxf(a->x, b->x) + far_, minf(a->z, b->z) - far_, maxf(a->z, b->z) + far_);
        all = (span){ mini(all.x0, q.x0), maxi(all.x1, q.x1), mini(all.z0, q.z0), maxi(all.z1, q.z1) };
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            float f; const float d = maxf(segment_distance(SAMPLE_POS(x), SAMPLE_POS(z), a, b, &f) - lerpf(a->w, b->w, f), 0);
            if (d > reach) continue;
            const int c = z * TERRAIN_N + x; const float g = 1 / ((d * d + 4) * (d * d + 4));
            s->near[c] = minf(s->near[c], d); s->value[c] = (sum[c] > 0 ? s->value[c] : 0) + g * lerpf(a->y, b->y, f); sum[c] += g;
        }
    }
    return all;
}
static void soft_end(strokes *s, float *sum, span q) {
    for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) { const int c = z * TERRAIN_N + x; if (sum[c] > 0) { s->value[c] /= sum[c]; sum[c] = 0; } }
}

static void carve_rivers(terrain *t, const world_plan *p, strokes *s, u8 *wet) {
    const int dry = t->map == MAP_DRY; const float reach = dry ? 80 : 46;
    float *sum = dry ? calloc((size_t)TERRAIN_N * TERRAIN_N, sizeof *sum) : 0;
    if (dry && !sum) die("terrain: out of memory");
    for (int r = 0; r < p->rivers; r++) {
        const span q = dry ? stroke_soft(s, sum, p->river_points[r], p->river_count[r], reach) : stroke(s, p->river_points[r], p->river_count[r], reach);
        if (dry) soft_end(s, sum, q);
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            const int c = z * TERRAIN_N + x; const float d = s->near[c];
            if (d > reach) continue;
            if (dry) {
                /* A bed of the dry country lies in a shallow valley: a low bank, then sides that rise gently. The valley
                 * knows nothing of the pools in the bed, and takes less and less from the land the further out. */
                const float v = s->value[c], bank = lerpf(v, maxf(v, 0.4f), smoothf(2, 16, d)) + 0.5f * smoothf(0, 5, d) + 0.14f * minf(d, 10) + 0.06f * maxf(d - 10, 0);
                /* Sharp in the bed itself: two beds side by side must not dig each other under the water */
                const float h = t->height[c], k = 0.2f + 1.3f * smoothf(2, 14, d), f = clampf(0.5f + 0.5f * (h - bank) / k, 0, 1);
                t->height[c] = maxf(lerpf(h, bank, f) - k * f * (1 - f), h - 10 * (1 - smoothf(25, reach, d)));
                wet[c] = (u8)maxf(wet[c], 255 * (1 - smoothf(1, 9, d)) * f);
                continue;
            }
            const float bank = s->value[c] + d * 0.16f + d * d * 0.012f + 0.5f * smoothf(0, 5, d);
            const float h = t->height[c], k = 1.5f, f = clampf(0.5f + 0.5f * (h - bank) / k, 0, 1);
            t->height[c] = lerpf(h, bank, f) - k * f * (1 - f) * 0.5f;       /* smooth minimum */
            wet[c] = (u8)maxf(wet[c], 255 * (1 - smoothf(1, 9, d)) * f);
        }
        stroke_clear(s, q);
    }
    free(sum);
}

/* Waterholes of the dry country: shallow bowls with a round bottom and banks that never get steeper than 11 degrees,
 * a little longer one way than the other. */
static void dig_pans(terrain *t, const world_plan *p) {
    for (int i = 0; i < p->pan_count; i++) {
        const path_point *o = p->pans + i;
        const float round = 0.8f, deep = -o->y, grade = sqrtf(deep * deep + 2 * round * deep) / o->w, reach = (7 + deep) / grade * 1.15f;
        const u32 k = hash_u32((u32)p->seed + 977u * (u32)i);
        const float turn = (float)(k & 1023) * (PI_F / 1023), c = cosf(turn), s = sinf(turn), longer = 1 + 0.15f * (float)(k >> 10 & 255) / 255;
        const span q = span_of(o->x - reach, o->x + reach, o->z - reach, o->z + reach);
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            const float dx = SAMPLE_POS(x) - o->x, dz = SAMPLE_POS(z) - o->z, a = (dx * c + dz * s) / longer, b = dz * c - dx * s;
            const float bowl = -deep - round + sqrtf(round * round + grade * grade * (a * a + b * b));
            float *h = t->height + z * TERRAIN_N + x; const float f = clampf(0.5f + 0.5f * (*h - bowl), 0, 1);
            *h = lerpf(*h, bowl, f) - f * (1 - f);
        }
    }
}
/* How near water is in the dry country: 255 at open water, 0 from 72 m away. A dry bed counts as water 44 m away, for a
 * narrow fringe of green. `far_` is scratch. */
static u8 *moisture(const terrain *t, float *far_, const u8 *wet) {
    const size_t cells = (size_t)TERRAIN_N * TERRAIN_N; u8 *out = malloc(cells);
    if (!out) die("terrain: out of memory");
    for (size_t i = 0; i < cells; i++) far_[i] = t->height[i] < -0.05f ? 0 : wet[i] > 150 ? 44 : 1e9f;
    const float side = TERRAIN_STEP, across = TERRAIN_STEP * 1.41421356f;
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        float *d = far_ + z * TERRAIN_N + x;
        if (x) *d = minf(*d, d[-1] + side);
        if (z) { *d = minf(*d, d[-TERRAIN_N] + side); if (x) *d = minf(*d, d[-TERRAIN_N - 1] + across); if (x < TERRAIN_N - 1) *d = minf(*d, d[-TERRAIN_N + 1] + across); }
    }
    for (int z = TERRAIN_N - 1; z >= 0; z--) for (int x = TERRAIN_N - 1; x >= 0; x--) {
        float *d = far_ + z * TERRAIN_N + x;
        if (x < TERRAIN_N - 1) *d = minf(*d, d[1] + side);
        if (z < TERRAIN_N - 1) { *d = minf(*d, d[TERRAIN_N] + side); if (x < TERRAIN_N - 1) *d = minf(*d, d[TERRAIN_N + 1] + across); if (x) *d = minf(*d, d[TERRAIN_N - 1] + across); }
    }
    for (size_t i = 0; i < cells; i++) out[i] = (u8)(255 * (1 - clampf(far_[i] / 72, 0, 1)));
    return out;
}

static void flatten_pois(terrain *t, world_plan *p) {
    for (int i = 0; i < p->poi_count; i++) {
        poi *o = p->pois + i; const float r = o->radius, reach = r * 1.25f + 24;
        double sum = 0; int n = 0;
        const span in = span_of(o->pos.x - r * 0.7f, o->pos.x + r * 0.7f, o->pos.z - r * 0.7f, o->pos.z + r * 0.7f);
        for (int z = in.z0; z <= in.z1; z++) for (int x = in.x0; x <= in.x1; x++) { sum += t->height[z * TERRAIN_N + x]; n++; }
        float y = (float)(sum / maxi(n, 1));
        /* Drowned blocks stand ankle deep or just dry. By the lake of the dry country they are dry until a flood comes. */
        y = o->kind != POI_DROWNED_BLOCK ? maxf(y, 1.4f) : t->map == MAP_DRY ? clampf(y, 0.45f, 1.1f) : clampf(y, -0.55f, 1.6f);
        o->pos.y = y;
        const span q = span_of(o->pos.x - reach, o->pos.x + reach, o->pos.z - reach, o->pos.z + reach);
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            const float dx = SAMPLE_POS(x) - o->pos.x, dz = SAMPLE_POS(z) - o->pos.z, d = sqrtf(dx * dx + dz * dz);
            float *h = t->height + z * TERRAIN_N + x;
            *h = lerpf(y, *h, smoothf(r, reach, d));
        }
    }
}

static void lay_roads(terrain *t, const world_plan *p, strokes *s, u8 *road) {
    enum { LINE_MAX_POINTS = 2048 };
    path_point *line = malloc(sizeof(path_point) * LINE_MAX_POINTS); float *raw = malloc(sizeof(float) * LINE_MAX_POINTS); u8 *fixed = malloc(LINE_MAX_POINTS);
    for (int r = 0; r < p->road_count; r++) {
        /* Even spacing makes the grade limit simple. */
        const path_point *src = p->points + p->roads[r].first; const int sn = p->roads[r].count;
        int n = 0; float carry = 0; const float gap = 4;
        for (int i = 0; i + 1 < sn; i++) {
            const float dx = src[i + 1].x - src[i].x, dz = src[i + 1].z - src[i].z, l = sqrtf(dx * dx + dz * dz);
            for (; carry < l && n < LINE_MAX_POINTS - 1; carry += gap) line[n++] = (path_point){ src[i].x + dx * carry / l, src[i].z + dz * carry / l, ROAD_HALF, 0 };
            carry -= l;
        }
        line[n++] = (path_point){ src[sn - 1].x, src[sn - 1].z, ROAD_HALF, 0 };
        for (int i = 0; i < n; i++) raw[i] = terrain_height(t, line[i].x, line[i].z);
        for (int i = 0; i < n; i++) {
            float sum = 0, weight = 0;
            for (int k = -9; k <= 9; k++) { const float w = 10 - fabsf((float)k); sum += w * raw[clampi(i + k, 0, n - 1)]; weight += w; }
            const biome b = terrain_biome(t, line[i].x, line[i].z);
            line[i].y = maxf(sum / weight, b == BIOME_COAST || b == BIOME_MARSH ? 0.45f : -0.35f);  /* causeways in the wetlands, fords in rivers */
            if (t->map == MAP_DRY) line[i].y = maxf(line[i].y, minf(raw[i], 0.3f));                /* and no ford beside the water: dry ground stays dry */
        }
        /* Both ends (a junction or a POI) and everything on POI ground are fixed. The rest keeps a walkable grade. */
        float grade = 0.24f * gap; int last = 0;
        for (int i = 0; i < n; i++) {
            fixed[i] = i == 0 || i == n - 1;
            for (int k = 0; k < p->poi_count && !fixed[i]; k++) {
                const float dx = line[i].x - p->pois[k].pos.x, dz = line[i].z - p->pois[k].pos.z, in = p->pois[k].radius + 10;
                if (dx * dx + dz * dz < in * in) fixed[i] = 1, raw[i] = p->pois[k].pos.y;
            }
            if (!fixed[i]) continue;
            line[i].y = raw[i];
            if (i - last > 1) grade = maxf(grade, fabsf(raw[i] - raw[last]) / (float)(i - last) * 1.02f);
            last = i;
        }
        for (int dir = 0; dir < 2; dir++) {
            float top = 1e9f, bottom = -1e9f;
            for (int k = 0; k < n; k++) {
                const int i = dir ? n - 1 - k : k;
                top += grade; bottom -= grade;
                if (fixed[i]) top = bottom = line[i].y;
                line[i].y = maxf(minf(line[i].y, top), bottom);
            }
        }
        for (int pass = 0; pass < 24; pass++) for (int i = 1; i < n; i++) {     /* cut and fill evenly instead of only cutting */
            const float e = line[i].y - line[i - 1].y, over = fabsf(e) - grade;
            if (over <= 0) continue;
            const float c = copysignf(over * 0.5f, e);
            if (!fixed[i - 1]) line[i - 1].y += c;
            if (!fixed[i]) line[i].y -= c;
        }
        for (int i = 1; i < n; i++) if (!fixed[i]) line[i].y = minf(line[i].y, line[i - 1].y + grade);
        for (int i = n - 2; i > 0; i--) if (!fixed[i]) line[i].y = minf(line[i].y, line[i + 1].y + grade);
        const span q = stroke(s, line, n, 22);
        for (int z = q.z0; z <= q.z1; z++) for (int x = q.x0; x <= q.x1; x++) {
            const int c = z * TERRAIN_N + x; const float d = s->near[c];
            if (d > 22) continue;
            const float width = clampf(4 + fabsf(t->height[c] - s->value[c]) * 1.8f, 6, 21);   /* gentler banks on taller cuts */
            t->height[c] = lerpf(s->value[c] , t->height[c], smoothf(0.8f, width, d));
            road[c] = (u8)maxf(road[c], 255 * (1 - smoothf(0, 2.2f, d)));
        }
        stroke_clear(s, q);
    }
    free(line); free(raw); free(fixed);
}

/* The dry edges, west and north, end in an escarpment nobody can climb. The basin has no sea: all four do. */
static void raise_rim(terrain *t, u32 seed) {
    const int all = t->map == MAP_DRY;
    for (int z = 0; z < TERRAIN_N; z++) for (int x = 0; x < TERRAIN_N; x++) {
        const int edge = all ? mini(mini(x, z), mini(TERRAIN_N - 1 - x, TERRAIN_N - 1 - z)) : mini(x, z);
        if (edge > 60) { if (z > 60 && !all) break; continue; }
        const float wx = SAMPLE_POS(x), wz = SAMPLE_POS(z);
        const float d = (float)edge * TERRAIN_STEP + 14 * noise2(wx / 70, wz / 70, seed);
        float *h = t->height + z * TERRAIN_N + x;
        const float dry = smoothf(-7, -4.5f, *h);                       /* ends in the sea just as steeply */
        *h += dry * (88 * (1 - smoothf(26, 66, d)) + 10 * noise2(wx / 30, wz / 30, seed + 1) * (1 - smoothf(20, 40, d)));
    }
    /* Where the land falls towards the edge the wall could end up walkable, so force a climb of 52 degrees. */
    for (int k = 22; k >= 8; k--) for (int i = 0; i < TERRAIN_N; i++) {
        float *n = t->height + k * TERRAIN_N + i, *w = t->height + i * TERRAIN_N + k;
        if (n[TERRAIN_N] > -4.5f) *n = maxf(*n, n[TERRAIN_N] + 2.6f);
        if (w[1] > -4.5f) *w = maxf(*w, w[1] + 2.6f);
        if (!all) continue;
        float *s = t->height + (TERRAIN_N - 1 - k) * TERRAIN_N + i, *e = t->height + i * TERRAIN_N + TERRAIN_N - 1 - k;
        if (s[-TERRAIN_N] > -4.5f) *s = maxf(*s, s[-TERRAIN_N] + 2.6f);
        if (e[-1] > -4.5f) *e = maxf(*e, e[-1] + 2.6f);
    }
}

/* Ground layers from biome, slope, height and noise. */
static void paint(terrain *t, const u8 *road, const u8 *wet, const u8 *green, u32 seed) {
    const int savanna = t->map == MAP_DRY;
    const vf step = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
    float *up = malloc(sizeof(float) * (TERRAIN_N + 8) * 4), *line = up + TERRAIN_N + 8, *down = line + TERRAIN_N + 8, *slope = down + TERRAIN_N + 8;
    for (int z = 0; z < TERRAIN_N; z++) {
        const float *hr = t->height + z * TERRAIN_N;
        const float *hu = t->height + maxi(z - 1, 0) * TERRAIN_N, *hd = t->height + mini(z + 1, TERRAIN_N - 1) * TERRAIN_N;
        for (int x = 0; x < TERRAIN_N; x++) {
            const float gx = (hr[mini(x + 1, TERRAIN_N - 1)] - hr[maxi(x - 1, 0)]) * 0.25f, gz = (hd[x] - hu[x]) * 0.25f;
            slope[x] = sqrtf(gx * gx + gz * gz); line[x] = hr[x];
        }
        for (int x = TERRAIN_N; x < TERRAIN_N + 8; x++) slope[x] = 0, line[x] = 0;
        for (int x = 0; x < TERRAIN_N; x += 8) {
            const int c = z * TERRAIN_N + x, n = mini(8, TERRAIN_N - x);
            u32 packed[8] = { 0 }; float rd[8] = { 0 }, wt[8] = { 0 }, gr[8] = { 0 };
            memcpy(packed, t->splat + c, (size_t)n * 4);
            for (int i = 0; i < n; i++) { rd[i] = road[c + i] * (1 / 255.f); wt[i] = wet[c + i] * (1 / 255.f); }
            if (green) for (int i = 0; i < n; i++) gr[i] = green[c + i] * (1 / 255.f);
            const vi pk = _mm256_loadu_si256((const vi *)packed);
            vf b[BIOME_COUNT]; vi rest = _mm256_set1_epi32(63);
            for (int i = 0; i < PACKED_BIOMES; i++) { const vi v = _mm256_and_si256(_mm256_srli_epi32(pk, 6 * i), _mm256_set1_epi32(63)); rest = _mm256_sub_epi32(rest, v); b[i] = _mm256_cvtepi32_ps(v) * VF(1 / 63.f); }
            b[BIOME_SAVANNA] = VF(0);
            vf land[ZONE_COUNT];                    /* the dry country: all savanna, and what was unpacked are its lands */
            if (savanna) {
                for (int i = 0; i < PACKED_BIOMES; i++) land[i] = b[i], b[i] = VF(0);
                land[ZONE_BETWEEN] = _mm256_cvtepi32_ps(_mm256_max_epi32(rest, _mm256_setzero_si256())) * VF(1 / 63.f); b[BIOME_SAVANNA] = VF(1);
            }
            const vf px = (VF((float)x) + step) * VF(TERRAIN_STEP), pz = VF((float)z * TERRAIN_STEP);
            const vf h = _mm256_loadu_ps(line + x), sl = _mm256_loadu_ps(slope + x), rv = _mm256_loadu_ps(rd), wv = _mm256_loadu_ps(wt);
            const vf n1 = vfbm(px, pz, 70, 3, seed + 80), n2 = vnoise(px * VF(1 / 14.f), pz * VF(1 / 14.f), seed + 85), n3 = vnoise(px * VF(1 / 210.f), pz * VF(1 / 210.f), seed + 86);
            const vf patch = vsmooth(-0.35f, 0.35f, n1 + n2 * VF(0.4f)), patch2 = vsmooth(0.05f, 0.5f, n3 + n2 * VF(0.35f));
            const vf cliff = vsmooth(0.62f, 0.95f, sl + n2 * VF(0.12f)), low = VF(1) - vsmooth(0.2f, 1.8f, h + n2 * VF(0.5f));
            vf g[GROUND_COUNT];
            for (int i = 0; i < GROUND_COUNT; i++) g[i] = VF(0);
            /* coast */
            g[GROUND_SAND] += b[0] * (VF(0.35f) + low * VF(0.5f)); g[GROUND_MUD] += b[0] * low * VF(0.35f);
            g[GROUND_RUBBLE] += b[0] * patch2 * VF(1.1f); g[GROUND_GRASS] += b[0] * (VF(1) - low) * patch * VF(0.9f); g[GROUND_DUST] += b[0] * (VF(1) - patch) * VF(0.3f);
            /* desert */
            g[GROUND_DUST] += b[1] * (VF(0.25f) + patch * VF(0.9f)); g[GROUND_SAND] += b[1] * (VF(1.05f) - patch * VF(0.9f)); g[GROUND_ROCK] += b[1] * vsmooth(0.35f, 0.7f, sl);
            /* forest */
            g[GROUND_FOREST] += b[2] * (VF(0.15f) + patch * VF(0.95f)); g[GROUND_GRASS] += b[2] * (VF(1.05f) - patch * VF(0.95f)); g[GROUND_DUST] += b[2] * patch2 * VF(0.35f);
            g[GROUND_MUD] += b[2] * low * VF(0.9f);
            /* highland */
            const vf snow = vsmooth(70, 135, h + n1 * VF(35)) * (VF(1) - vsmooth(0.5f, 0.85f, sl + n2 * VF(0.1f)));
            g[GROUND_SNOW] += b[3] * snow * VF(1.3f); g[GROUND_ROCK] += b[3] * (VF(1) - snow) * (VF(0.3f) + vsmooth(0.3f, 0.7f, sl)); g[GROUND_GRASS] += b[3] * (VF(1) - snow) * VF(0.5f) * patch;
            g[GROUND_FOREST] += b[3] * (VF(1) - snow) * VF(0.4f) * (VF(1) - patch);
            /* marsh */
            g[GROUND_MUD] += b[4] * (VF(0.45f) + low); g[GROUND_GRASS] += b[4] * patch * (VF(1) - low) * VF(1.2f); g[GROUND_FOREST] += b[4] * (VF(1) - patch) * (VF(1) - low) * VF(0.4f);
            /* savanna: green by the water, mud at its edge and under it where it is shallow. Away from it dust and sand with
             * tufts of dry grass, sand on the dunes, rock on the hills, on slopes and on the mesas' tops.
             * Only where it grows, so that not a bit of the older maps changes */
            if (savanna) {
                const vf ms = _mm256_loadu_ps(gr), plain = land[ZONE_PLAIN], dune = land[ZONE_DUNES], hill = land[ZONE_HILLS], pale = vsmooth(0.3f, 0.7f, land[ZONE_SPARE]);
                const vf dry = vsmooth(-0.5f, 0.15f, h), belt = vsmooth(0.12f, 0.5f, ms + n2 * VF(0.12f)) * dry, bare = VF(1) - belt;
                /* Flats of dust and flats of sand, hundreds of metres across, and tufts of dry grass: many on the plain */
                const vf flat = vsmooth(-0.3f, 0.4f, n3 + n1 * VF(0.3f));
                const vf tuft = vsmooth(-0.15f, 0.45f, n1 * VF(0.8f) + n2 * VF(0.3f) + n3 * VF(0.3f)) * plain * VF(1.9f) + vsmooth(0.3f, 0.75f, n1 * VF(0.8f) + n3 * VF(0.6f)) * (land[ZONE_BETWEEN] + land[ZONE_MESA]) * VF(0.5f);
                g[GROUND_GRASS] += belt * VF(1.6f) + bare * tuft;
                g[GROUND_MUD] += vsmooth(0.88f, 0.96f, ms + n2 * VF(0.02f)) * (VF(1) - vsmooth(1.5f, 3.5f, VF(0) - h)) * VF(2.2f);
                g[GROUND_DUST] += bare * (VF(0.4f) + flat * VF(0.6f) + patch * VF(0.3f)) * (VF(1) - dune) * (VF(1) - pale);
                g[GROUND_SAND] += bare * ((VF(0.95f) - flat * VF(0.7f) - patch * VF(0.2f)) * (VF(1) - hill * VF(0.7f)) + dune * VF(1.6f) + pale * VF(2.5f)) + (VF(1) - dry) * VF(0.8f);
                g[GROUND_ROCK] += bare * (vsmooth(0.3f, 0.65f, sl) * VF(1.2f) + hill * (VF(0.6f) + patch2 * VF(0.5f)) + land[ZONE_MESA] * vsmooth(44, 52, h) * VF(0.7f));
            }

            for (int i = 0; i < GROUND_COUNT; i++) g[i] *= (VF(1) - cliff) * (VF(1) - wv * VF(0.85f)) * (VF(1) - rv * VF(0.85f));
            g[GROUND_ROCK] += cliff * VF(0.96f) * (VF(1) - rv);
            /* The climate of a wall, the renderer colours the rock by it and lets snow lie on its ledges */
            { const vf hint = cliff * VF(0.24f) * (VF(1) - rv); g[GROUND_SNOW] += hint * b[3] * vsmooth(60, 120, h + n1 * VF(35)); g[GROUND_DUST] += hint * b[1]; g[GROUND_FOREST] += hint * (b[2] + b[4]); if (savanna) g[GROUND_DUST] += hint * b[5]; }
            if (savanna) g[GROUND_SAND] += wv * VF(1.4f);       /* a dry bed has a floor of sand */
            else { g[GROUND_MUD] += wv * VF(0.7f); g[GROUND_SAND] += wv * patch * VF(0.5f); }
            g[GROUND_RUBBLE] += rv * VF(1.1f);

            vf sum = VF(1e-6f); for (int i = 0; i < GROUND_COUNT; i++) sum += g[i];
            const vf scale = VF(15) / sum;
            vi out = _mm256_setzero_si256(), left = _mm256_set1_epi32(15), best = _mm256_setzero_si256(); vf top = VF(-1);
            for (int i = 0; i < GROUND_COUNT; i++) {
                const vf v = g[i] * scale; const vi q = _mm256_cvttps_epi32(v);
                out = _mm256_or_si256(out, _mm256_slli_epi32(q, 4 * i)); left = _mm256_sub_epi32(left, q);
                const vf m = _mm256_cmp_ps(v, top, _CMP_GT_OQ);
                best = _mm256_blendv_epi8(best, _mm256_set1_epi32(4 * i), _mm256_castps_si256(m)); top = _mm256_max_ps(v, top);
            }
            out = _mm256_add_epi32(out, _mm256_sllv_epi32(left, best));       /* rounding goes to the heaviest layer */
            _mm256_storeu_si256((vi *)packed, out); memcpy(t->splat + c, packed, (size_t)n * 4);
        }
    }
    free(up);
}

void terrain_finish(terrain *t) {
    const size_t cells = (size_t)TERRAIN_N * TERRAIN_N;
    world_plan *p = plan_create(t->seed, (world_map)t->map, t->gen);
    strokes s = { malloc(cells * 4), malloc(cells * 4) };
    u8 *road = calloc(cells, 1), *wet = calloc(cells, 1);
    if (!s.near || !s.value || !road || !wet) die("terrain: out of memory");
    for (size_t i = 0; i < cells; i++) s.near[i] = 1e9f;
    const u32 seed = hash_u32((u32)(t->seed ^ t->seed >> 32));
    add_plan(t, p);
    droplets(t, 170000);
    carve_rivers(t, p, &s, wet);
    dig_pans(t, p);
    flatten_pois(t, p);
    lay_roads(t, p, &s, road);
    raise_rim(t, seed);
    t->cave_count = 0;                                           /* of the world this ground was before, if any */
    if (t->gen >= 1) caves_place(t, p, road, wet);
    u8 *green = t->map == MAP_DRY ? moisture(t, s.near, wet) : 0;
    paint(t, road, wet, green, seed);
    free(p); free(s.near); free(s.value); free(road); free(wet); free(green);
}
void terrain_generate(terrain *t, u64 seed, world_map map, int gen) {
    terrain_rows(t, seed, map, gen, 0, TERRAIN_N);
    terrain_finish(t);
}

/* ---- queries ---- */
static inline const float *cell_of(const terrain *t, float x, float z, float *fx, float *fz) {
    const float gx = clampf((x + WORLD_HALF) * (1 / TERRAIN_STEP), 0, TERRAIN_N - 1), gz = clampf((z + WORLD_HALF) * (1 / TERRAIN_STEP), 0, TERRAIN_N - 1);
    const int ix = mini((int)gx, TERRAIN_N - 2), iz = mini((int)gz, TERRAIN_N - 2);
    *fx = gx - (float)ix; *fz = gz - (float)iz;
    return t->height + iz * TERRAIN_N + ix;
}
float terrain_height(const terrain *t, float x, float z) {
    float fx, fz; const float *h = cell_of(t, x, z, &fx, &fz);
    const float a = h[0], b = h[1], c = h[TERRAIN_N], d = h[TERRAIN_N + 1];
    return fx + fz <= 1 ? a + (b - a) * fx + (c - a) * fz : d + (c - d) * (1 - fx) + (b - d) * (1 - fz);
}
vec3 terrain_normal(const terrain *t, float x, float z) {
    float fx, fz; const float *h = cell_of(t, x, z, &fx, &fz);
    const float a = h[0], b = h[1], c = h[TERRAIN_N], d = h[TERRAIN_N + 1];
    return v3_norm(fx + fz <= 1 ? v3(a - b, TERRAIN_STEP, a - c) : v3(c - d, TERRAIN_STEP, b - d));
}
static int nearest_sample(float x, float z) {
    return clampi((int)floorf((z + WORLD_HALF) / TERRAIN_STEP + 0.5f), 0, TERRAIN_N - 1) * TERRAIN_N + clampi((int)floorf((x + WORLD_HALF) / TERRAIN_STEP + 0.5f), 0, TERRAIN_N - 1);
}
biome terrain_biome(const terrain *t, float x, float z) { return (biome)t->biome[nearest_sample(x, z)]; }
ground terrain_ground(const terrain *t, float x, float z) {
    const u32 s = t->splat[nearest_sample(x, z)]; int best = 0;
    for (int i = 1; i < GROUND_COUNT; i++) if ((s >> 4 * i & 15) > (s >> 4 * best & 15)) best = i;
    return (ground)best;
}
int terrain_pois(const terrain *t, poi out[MAX_POIS]) {
    world_plan *p = plan_create(t->seed, (world_map)t->map, t->gen);
    const int n = p->poi_count;
    memset(out, 0, sizeof(poi) * MAX_POIS); memcpy(out, p->pois, sizeof(poi) * (size_t)n);
    for (int i = 0; i < n; i++) out[i].pos.y = terrain_height(t, out[i].pos.x, out[i].pos.z);
    free(p);
    return n;
}
