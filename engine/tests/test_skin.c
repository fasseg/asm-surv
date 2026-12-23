/* Skinned copies come and go. Thousands are made and destroyed in random order while they are posed and drawn.
 * Their room must not grow, no two may share vertices, draw slots or an id, an id must rest while frames are in
 * flight, and a fixed set of figures must look the same before, during and after: wherever their copies lie.
 * Depth, normals and roughness are compared to the bit. The lit picture has grain that never repeats and water
 * that moves with the clock, so it only has to stay as close to the reference pictures as they are to each other.
 * Run with --validate it also proves the passes stay in order. */
#include "engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WITNESSES = 24, DECOYS = 4, SLOTS = 600, OPS = 48, ROUNDS = 6, SETTLE = 6, REFS = 4, VIEWS = 4, SLACK = 3, MAX_OFF = 200,
       NOISE = 64, SHOT = 40,   /* the shading's noise repeats every so many frames: lit pictures are taken at the same point of it */
       PERIOD = 2 * NOISE, ROUND = NOISE + SHOT - SETTLE,
       IN_FLIGHT = 2 /* FRAMES_IN_FLIGHT in src/inc/gfx.inc */, MAX_COPIES = 4096, MAX_IDS = 2 * MAX_COPIES, ROOM = 5 << 20 /* DYN_VERTICES there */,
       BIG = 5000, SMALL = 4 /* demo.pak: so many vertices from mesh 0 on, and its cube */ };
extern const uint8_t *g_mesh_table;                           /* the engine's own copy, 96 bytes a mesh */
extern const struct skin_job { uint32_t src, dst, count, skin_first, first_bone, pad[3]; } g_skin_jobs[];
extern const uint32_t g_skin_job_count;                       /* the poses the next frame will run */

typedef struct { uint32_t id, mesh, count, first, bin, cutout, fresh; } copy;   /* fresh: not posed yet */
typedef struct { uint32_t first, count, cutout; float radius; } source;
typedef struct { unsigned w, h; unsigned char *rgb; } image;

static const char *pak, *dir;
static source *sources;
static uint32_t source_count, pak_vertices;
static copy witness[WITNESSES], decoy[DECOYS], slot[SLOTS];
static uint32_t first_ids[WITNESSES], first_at[WITNESSES];
static int destroyed_at[MAX_IDS];
static uint64_t base;                                         /* first instance of ours */
static const uint32_t views[VIEWS] = { 0, 6, 2, 4 };          /* eng_gfx.debug_view: lit, depth, normals, roughness */
static const char *const view_names[VIEWS] = { "lit", "depth", "normal", "rough" };
static const eng_gfx gfx = { .render_scale = 1, .shadow_size = 2048, .shadow_distance = 120, .lod_scale = 1, .brightness = 1 };
static image refs[REFS][VIEWS], shot;
static int frame, failures, checks, waiting, limits_at = 1 << 30;
static long made, destroyed, posed, live_vertices, live_copies, live_cutouts, live_unposed, peak_vertices;
static long churn_calls, peak_churn;
static uint64_t op_ns, flush_ns;
static uint32_t seed = 12345, most_ids, reach;

#define CHECK(c) do { checks++; if (!(c)) { failures++; if (failures < 20) printf("frame %d, line %d: %s\n", frame, __LINE__, #c); } } while (0)

static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static void read_pak(void) {
    FILE *f = fopen(pak, "rb");
    uint32_t h[8];
    uint64_t off[7];
    if (!f || fread(h, 4, 8, f) != 8 || fread(off, 8, 7, f) != 7) eng_panic("test_skin: cannot read the pak");
    pak_vertices = h[2];
    source_count = h[4];
    uint8_t *meshes = malloc((size_t)h[4] * 96), *materials = malloc((size_t)h[5] * 64);
    sources = calloc(h[4], sizeof *sources);
    fseek(f, (long)off[2], SEEK_SET);
    if (fread(meshes, 96, h[4], f) != h[4]) eng_panic("test_skin: short pak");
    fseek(f, (long)off[3], SEEK_SET);
    if (fread(materials, 64, h[5], f) != h[5]) eng_panic("test_skin: short pak");
    fclose(f);
    for (uint32_t i = 0; i < h[4]; i++) {
        uint32_t material;
        memcpy(&sources[i].first, meshes + i * 96 + 16, 4);
        memcpy(&material, meshes + i * 96 + 20, 4);
        memcpy(&sources[i].radius, meshes + i * 96 + 12, 4);
        uint32_t flags;
        memcpy(&flags, materials + material * 64 + 44, 4);
        sources[i].cutout = (flags & 3) != 0;
    }
    for (uint32_t i = 0; i < h[4]; i++) {                      /* a mesh's vertices end where the next ones begin */
        uint32_t end = pak_vertices;
        for (uint32_t k = 0; k < h[4]; k++) if (sources[k].first > sources[i].first && sources[k].first < end) end = sources[k].first;
        sources[i].count = end - sources[i].first;
    }
    free(meshes); free(materials);
}

static copy *each_copy(int i) { return i < WITNESSES ? &witness[i] : i < WITNESSES + DECOYS ? &decoy[i - WITNESSES] : &slot[i - WITNESSES - DECOYS]; }

/* Makes a copy and checks it against every other one alive */
static int make(copy *c, uint32_t mesh, uint32_t count) {
    const eng_scene *s = eng_scene_get();
    const uint32_t statics = source_count;
    const uint32_t id = eng_skin_create(mesh, sources[mesh].first, count);
    if (id == ENG_NO_MESH) return 0;
    copy n = { id, mesh, count, 0, 0, sources[mesh].cutout, 1 };
    memcpy(&n.first, g_mesh_table + (size_t)id * 96 + 16, 4);
    memcpy(&n.bin, g_mesh_table + (size_t)id * 96 + 28, 4);
    CHECK(id >= statics && id < statics + MAX_IDS && id < s->mesh_count && !eng_skin_posed(id));
    CHECK(n.first >= pak_vertices && n.first + count <= pak_vertices + ROOM);
    if (id >= statics && id < statics + MAX_IDS && !waiting) CHECK(frame - destroyed_at[id - statics] >= IN_FLIGHT);
    for (int i = 0; i < WITNESSES + DECOYS + SLOTS; i++) {
        const copy *o = each_copy(i);
        if (o->id == ENG_NO_MESH) continue;
        CHECK(o->id != id && o->bin != n.bin);
        CHECK(o->first + o->count <= n.first || n.first + count <= o->first);
    }
    *c = n;
    made++; live_unposed++; live_copies++; live_vertices += count; live_cutouts += n.cutout;
    if (live_vertices > peak_vertices) peak_vertices = live_vertices;
    if (!waiting && id - statics >= most_ids) most_ids = id - statics + 1;
    if (!waiting && n.first + count - pak_vertices > reach) reach = n.first + count - pak_vertices;
    return 1;
}

static void unmake(copy *c) {
    if (c->id == ENG_NO_MESH) return;
    eng_skin_destroy(c->id);
    CHECK(!eng_skin_posed(c->id) && !eng_skin_posed(ENG_NO_MESH) && !eng_skin_posed(0));
    destroyed_at[c->id - source_count] = frame;
    destroyed++; live_copies--; live_vertices -= c->count; live_cutouts -= c->cutout; live_unposed -= c->fresh;
    c->id = ENG_NO_MESH;
}

static void usage_matches(void) {
    eng_skin_usage u;
    eng_skin_usage_get(&u);
    CHECK(u.copies == (uint32_t)live_copies && u.vertices == (uint32_t)live_vertices && u.cutouts == (uint32_t)live_cutouts && u.unposed == (uint32_t)live_unposed);
    CHECK(u.free_ranges <= u.copies + 1 && u.largest_free <= u.vertex_limit - u.vertices);
    CHECK(u.copy_limit == MAX_COPIES && u.vertex_limit == ROOM);
    if (frame < limits_at) CHECK(u.waits == 0);                 /* ids were never short */
}

/* The GPU runs a frame's poses at once: each must write the vertices of one living copy, and no two the same.
 * A pose left over from a destroyed copy, or the first of two for one copy, would break that */
static void jobs_sound(void) {
    static uint8_t taken[WITNESSES + DECOYS + SLOTS];
    memset(taken, 0, sizeof taken);
    for (uint32_t j = 0; j < g_skin_job_count; j++) {
        const struct skin_job *job = &g_skin_jobs[j];
        if (!job->count) continue;
        int owner = -1;
        for (int i = 0; i < WITNESSES + DECOYS + SLOTS && owner < 0; i++) {
            const copy *c = each_copy(i);
            if (c->id != ENG_NO_MESH && c->first == job->dst && c->count == job->count) owner = i;
        }
        CHECK(owner >= 0);
        if (owner >= 0) { CHECK(!taken[owner]); taken[owner] = 1; }
    }
}

static void show(uint64_t i, const copy *c, float x, float y, float z, float size) {
    eng_scene *s = eng_scene_get();
    s->px[i] = x; s->py[i] = y; s->pz[i] = z;
    s->qx[i] = s->qy[i] = s->qz[i] = 0; s->qw[i] = 1;
    s->scale[i] = c && c->id != ENG_NO_MESH ? size / sources[c->mesh].radius : 1;
    s->mesh[i] = c ? c->id : ENG_NO_MESH;
    s->tint[i] = 0x80ffffff;
    eng_scene_touch(i, 1, 0);
}

static void pose(copy *c, float bend) {
    const float r = sources[c->mesh].radius;
    const float bones[24] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, bend * r, 0, 1, 0, bend * r * 0.5f, 0, 0, 1, 0 };
    eng_skin_pose(&c->id, 1, bones, 2);
    CHECK(eng_skin_posed(c->id));
    live_unposed -= c->fresh;
    c->fresh = 0;
    posed++;
}

static void witness_show(int i) { show(base + (uint64_t)i, &witness[i], (float)(i % 6) * 3.4f - 8.5f, 26 - (float)(i / 6) * 3.4f, 0, 1.2f); }
static void witnesses_make(void) {
    for (int i = 0; i < WITNESSES; i++) {
        const uint32_t mesh = (uint32_t)i % source_count;
        if (!make(&witness[i], mesh, sources[mesh].count)) eng_panic("test_skin: no room for the fixed figures");
        witness_show(i);
    }
}
/* still: the pose the pictures are taken in */
static void witnesses_pose(int still) {
    for (int i = 0; i < WITNESSES; i++) pose(&witness[i], 0.25f * sinf((float)i * 1.3f + (still ? 0 : (float)frame * 0.2f)));
}

static void slot_show(int i, int hidden) {
    show(base + WITNESSES + DECOYS + (uint64_t)i, hidden ? 0 : &slot[i], (float)(i % 30) * 2 - 29, 34 - (float)(i / 30) * 2, -12, 0.8f);
}

static void churn(int hidden) {
    const uint64_t t0 = eng_time_ns();
    /* Poses first, so that some copies are destroyed with a pose under way */
    for (int i = 0; i < SLOTS; i++) if (slot[i].id != ENG_NO_MESH && rnd(3)) pose(&slot[i], 0.3f * sinf((float)(frame + i)));
    for (int k = 0; k < OPS; k++) {
        const int i = (int)rnd(SLOTS);
        if (slot[i].id != ENG_NO_MESH) {
            slot_show(i, 1);
            unmake(&slot[i]);
        } else {
            const uint32_t mesh = rnd(source_count), room = pak_vertices - sources[mesh].first - sources[mesh].count;
            if (!make(&slot[i], mesh, sources[mesh].count + rnd(room < 700 ? room + 1 : 700))) { CHECK(!"a copy during the churn"); continue; }
            slot_show(i, hidden);
            /* Some are drawn before they have a pose, some get two in a frame */
            if (rnd(4)) pose(&slot[i], 0.2f);
            if (!rnd(4)) pose(&slot[i], -0.2f);
        }
    }
    op_ns += eng_time_ns() - t0;
    churn_calls = made + destroyed + posed;
    peak_churn = peak_vertices;
    usage_matches();
    jobs_sound();
}

static void load(image *im, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f || fscanf(f, "P6 %u %u 255", &im->w, &im->h) != 2) eng_panic("test_skin: bad screenshot");
    fgetc(f);
    const size_t size = (size_t)im->w * im->h * 3;
    im->rgb = realloc(im->rgb, size);
    if (!im->rgb || fread(im->rgb, 1, size, f) != size) eng_panic("test_skin: short screenshot");
    fclose(f);
}

static const char *shot_path(const char *name, int n, int view) {
    static char path[512];
    snprintf(path, sizeof path, "%s/skin_%s%d_%s.ppm", dir, name, n, view_names[view]);
    return path;
}

/* One picture a frame, in each view. Frame `at` of the series is the lit one */
static void shoot(const char *name, int n, int at) {
    if (at < 0 || at > VIEWS) return;
    eng_gfx g = gfx;
    g.debug_view = views[at % VIEWS];
    eng_gfx_set(&g);
    if (at == 0) eng_gfx_reset_history();                      /* the exposure starts from this picture alone */
    if (at < VIEWS) eng_screenshot(shot_path(name, n, at));
}

/* solid: only where the reference depth shows something. The engine leaves normals and roughness of the sky's
 * pixels as they were, so there they tell of earlier frames */
static long differing(const image *a, const image *b, int solid) {
    const image *depth = &refs[0][1];
    long n = 0;
    if (a->w != b->w || a->h != b->h) return -1;
    for (size_t p = 0; p < (size_t)a->w * a->h; p++) {
        if (solid && !memcmp(depth->rgb + p * 3, depth->rgb, 3)) continue;   /* the first pixel is sky */
        n += memcmp(a->rgb + p * 3, b->rgb + p * 3, 3) != 0;
    }
    return n;
}

/* The lit picture: every channel within SLACK of what the reference pictures span there */
static long off_lit(const image *im) {
    long n = 0;
    for (size_t i = 0; i < (size_t)im->w * im->h * 3; i += 3) {
        int off = 0;
        for (int c = 0; c < 3; c++) {
            int lo = 255, hi = 0;
            for (int r = 0; r < REFS; r++) { const int v = refs[r][0].rgb[i + (size_t)c]; lo = v < lo ? v : lo; hi = v > hi ? v : hi; }
            off |= im->rgb[i + (size_t)c] < lo - SLACK || im->rgb[i + (size_t)c] > hi + SLACK;
        }
        n += off;
    }
    return n;
}

static void compare(const char *name, int n) {
    long lit = 0, exact[VIEWS] = { 0 };
    for (int v = 0; v < VIEWS; v++) {
        load(&shot, shot_path(name, n, v));
        if (v) exact[v] = differing(&shot, &refs[0][v], v > 1);
        else lit = off_lit(&shot);
    }
    printf("%s %d: lit %ld pixels off, depth %ld, normals %ld, roughness %ld differ\n", name, n, lit, exact[1], exact[2], exact[3]);
    CHECK(lit <= MAX_OFF);
    CHECK(exact[1] == 0 && exact[2] == 0 && exact[3] == 0);
}

/* The limits, each reached and left again within a frame */
static void limits(void) {
    static copy many[MAX_COPIES];
    eng_skin_usage before, u;
    eng_skin_usage_get(&before);
    int n = 0;
    limits_at = frame;
    for (int i = 0; i < MAX_COPIES; i++) many[i].id = ENG_NO_MESH;

    /* Ids: as many copies as there can be, and all that were added go and come back in this frame. Nothing
     * waits for the GPU and no id comes back early: there are twice as many ids as copies */
    const uint32_t ids_before = most_ids, reach_before = reach;
    while (n < MAX_COPIES && make(&many[n], SMALL, sources[SMALL].count)) n++;
    eng_skin_usage_get(&u);
    CHECK(u.copies == u.copy_limit && u.waits == 0);
    for (int i = 0; i < n; i++) unmake(&many[i]);
    int back = 0;
    for (int i = 0; i < n; i++) back += make(&many[i], SMALL, sources[SMALL].count);
    eng_skin_usage_get(&u);
    CHECK(back == n && u.copies == u.copy_limit && u.waits == 0 && u.resting >= (uint32_t)n);
    printf("ids: %d copies beside %u others replaced within a frame without waiting, %u ids resting\n", n, before.copies, u.resting);
    for (int i = 0; i < n; i++) unmake(&many[i]);
    most_ids = ids_before; reach = reach_before;
    n = 0;

    /* Vertices: until none of BIG fits. Then every second one goes: the holes they leave are free at once,
     * and the longest free run is all that can be had */
    waiting = 1;
    while (n < MAX_COPIES && make(&many[n], 0, BIG)) n++;
    eng_skin_usage_get(&u);
    CHECK(n > 100 && u.largest_free < BIG && u.vertices == (uint32_t)live_vertices);
    for (int i = 0; i < n; i += 2) unmake(&many[i]);
    eng_skin_usage_get(&u);
    copy one = { .id = ENG_NO_MESH };
    CHECK(u.largest_free >= BIG);
    CHECK(!make(&one, 0, u.largest_free + 1));
    CHECK(make(&one, 0, u.largest_free));
    unmake(&one);
    for (int i = 1; i < n; i += 2) unmake(&many[i]);
    eng_skin_usage_get(&u);
    CHECK(u.free_ranges == before.free_ranges && u.largest_free == before.largest_free && u.vertices == before.vertices);
    printf("vertices: %d copies of %d filled them, %u free ranges afterwards as before\n", n, BIG, u.free_ranges);

    /* Far more are made and destroyed in one frame than there are ids. The engine waits for the GPU, it does not fail */
    const uint64_t t0 = eng_time_ns();
    int refused = 0;
    for (int i = 0; i < 10000; i++) {
        if (!make(&one, SMALL, sources[SMALL].count)) { refused++; continue; }
        unmake(&one);
    }
    flush_ns = eng_time_ns() - t0;
    CHECK(refused == 0);

    /* Cut-out copies and copies as such: exactly as many as the limits say */
    uint32_t cutout = 0;
    while (cutout < source_count && !sources[cutout].cutout) cutout++;
    n = 0;
    if (cutout < source_count) {
        while (n < MAX_COPIES && make(&many[n], cutout, sources[cutout].count)) n++;
        eng_skin_usage_get(&u);
        CHECK(u.cutouts == u.cutout_limit);
        unmake(&many[0]);
        CHECK(make(&many[0], cutout, sources[cutout].count));     /* draw slots do not rest */
        printf("cut-out copies: %u of %u\n", u.cutouts, u.cutout_limit);
    }
    while (n < MAX_COPIES && make(&many[n], SMALL, sources[SMALL].count)) n++;
    eng_skin_usage_get(&u);
    CHECK(u.copies == u.copy_limit);
    CHECK(u.waits > 0);
    printf("copies: %u of %u, the engine has waited for resting ids %u times\n", u.copies, u.copy_limit, u.waits);
    for (int i = 0; i < n; i++) unmake(&many[i]);
    waiting = 0;
    eng_skin_usage_get(&u);
    CHECK(u.copies == before.copies && u.vertices == before.vertices && u.free_ranges == before.free_ranges);
    usage_matches();
}

static void on_init(void *user) {
    (void)user;
    read_pak();
    if (source_count <= SMALL || sources[0].first + BIG > pak_vertices || sources[SMALL].cutout) eng_panic("test_skin: made for the demo pak");
    if (eng_scene_load(pak, 1024)) eng_panic("test_skin: cannot load the pak");
    eng_scene *s = eng_scene_get();
    static eng_skin_vertex *skin;
    skin = malloc(sizeof *skin * (pak_vertices + BIG));
    for (uint32_t i = 0; i < pak_vertices + BIG; i++) skin[i] = (eng_skin_vertex){ { 0, 1, 0, 0 }, { 128, 127, 0, 0 } };
    eng_skin_vertices_set(skin, pak_vertices + BIG);
    for (int i = 0; i < WITNESSES + DECOYS + SLOTS; i++) each_copy(i)->id = ENG_NO_MESH;
    for (int i = 0; i < MAX_IDS; i++) destroyed_at[i] = -100;
    base = s->count;
    s->count += WITNESSES + DECOYS + SLOTS;
    for (int i = 0; i < WITNESSES + DECOYS + SLOTS; i++) show(base + (uint64_t)i, 0, 0, 0, 0, 1);

    /* Nothing in the picture may depend on the clock */
    eng_env *e = eng_env_get();
    *e = (eng_env){ .sun_color = { 17, 15.5f, 13.5f }, .ambient = 1, .fog_color = { 0.6f, 0.65f, 0.7f }, .water_level = -1000,
                    .exposure = 1, .saturation = 1, .tint = { 1, 1, 1 }, .sky_sun = { 0.4f, 0.8f, 0.4f } };
    eng_sun_set(e->sky_sun);
    eng_gfx_set(&gfx);
    const eng_camera camera = { { 0, 21, 22 }, 0, 0, 1.0f, 0.05f };
    eng_camera_set(&camera);
}

static void on_update(void *user, const eng_frame *f) {
    (void)user; (void)f;
    enum { CHURN_FROM = REFS * NOISE, LIMITS = CHURN_FROM + ROUNDS * PERIOD, CLEAR = LIMITS + 1,
           AGAIN = CLEAR + IN_FLIGHT + 1, LAST = LIMITS + NOISE + SHOT, EMPTY = LAST + VIEWS + 1, END = EMPTY + 1 };
    if (frame == 0) {
        copy none = { .id = ENG_NO_MESH };
        CHECK(!make(&none, 0, 0));                              /* nothing to copy */
        eng_skin_destroy(ENG_NO_MESH);
        witnesses_make();
        CHECK(eng_skin_create(witness[0].id, 0, 4) == ENG_NO_MESH); /* only the pak's meshes can be copied */
        for (int i = 0; i < WITNESSES; i++) { first_ids[i] = witness[i].id; first_at[i] = witness[i].first; }
    }
    eng_skin_usage bones;
    eng_skin_usage_get(&bones);
    CHECK(bones.bones == 0);                                    /* a frame starts without any to share */
    if (frame < CHURN_FROM) {
        /* The fixed figures alone, several times over. Views that are compared to the bit must agree among themselves */
        witnesses_pose(1);
        eng_skin_usage_get(&bones);
        CHECK(bones.bones == 2 * WITNESSES);
        const int r = frame / NOISE, at = frame % NOISE - SHOT;
        shoot("ref", r, at);
        if (at == VIEWS) for (int v = 0; v < VIEWS; v++) {
            load(&refs[r][v], shot_path("ref", r, v));
            if (v && r) CHECK(differing(&refs[r][v], &refs[0][v], v > 1) == 0);
        }
        if (frame == CHURN_FROM - 1) {
            long worst = 0;
            for (int k = 1; k < REFS; k++) { const long n = differing(&refs[k][0], &refs[0][0], 0); worst = n > worst ? n : worst; }
            printf("reference pictures: lit ones differ in up to %ld pixels of %u\n", worst, refs[0][0].w * refs[0][0].h);
        }
    } else if (frame < LIMITS) {
        const int round = (frame - CHURN_FROM) / PERIOD, at = (frame - CHURN_FROM) % PERIOD;
        if (at < ROUND || at > ROUND + SETTLE + VIEWS) {
            witnesses_pose(0);
            churn(0);
        } else {
            /* Pictures in the middle of it: what churns is alive and posed but hidden, the fixed figures are made
             * anew wherever there is room now, and copies without a pose stand in front of them: those draw nothing */
            if (at == ROUND) {
                for (int i = 0; i < SLOTS; i++) slot_show(i, 1);
                for (int i = 0; i < WITNESSES; i++) { show(base + (uint64_t)i, 0, 0, 0, 0, 1); unmake(&witness[i]); }
                witnesses_make();
                for (int i = 0; i < DECOYS; i++) {
                    CHECK(make(&decoy[i], (uint32_t)(1 + i * 5) % source_count, sources[(1 + i * 5) % source_count].count));
                    show(base + WITNESSES + (uint64_t)i, &decoy[i], (float)i * 3 - 4.5f, 21, 8, 2);
                }
            }
            witnesses_pose(1);
            churn(1);
            shoot("round", round, at - ROUND - SETTLE);
            if (at == ROUND + SETTLE + VIEWS) {
                compare("round", round);
                for (int i = 0; i < DECOYS; i++) { show(base + WITNESSES + (uint64_t)i, 0, 0, 0, 0, 1); unmake(&decoy[i]); }
                for (int i = 0; i < SLOTS; i++) slot_show(i, 0);
            }
        }
    } else if (frame == LIMITS) {
        witnesses_pose(1);
        limits();
    } else if (frame == CLEAR) {
        /* Everything goes: the room is whole again */
        for (int i = 0; i < WITNESSES + DECOYS + SLOTS; i++) { show(base + (uint64_t)i, 0, 0, 0, 0, 1); unmake(each_copy(i)); }
        eng_skin_usage u;
        eng_skin_usage_get(&u);
        CHECK(u.copies == 0 && u.cutouts == 0 && u.vertices == 0 && u.free_ranges == 1 && u.largest_free == u.vertex_limit);
    } else if (frame < AGAIN) {
        /* the ids rest */
    } else if (frame < EMPTY) {
        /* And the same calls as at the start lead to the same layout */
        if (frame == AGAIN) {
            eng_skin_usage u;
            eng_skin_usage_get(&u);
            CHECK(u.resting == 0);
            witnesses_make();
            for (int i = 0; i < WITNESSES; i++) CHECK(witness[i].id == first_ids[i] && witness[i].first == first_at[i]);
        }
        witnesses_pose(1);
        shoot("end", 0, frame - LAST);
        if (frame == LAST + VIEWS) compare("end", 0);
    } else if (frame == EMPTY) {
        /* The comparison means something: without the figures the picture is another */
        for (int i = 0; i < WITNESSES; i++) show(base + (uint64_t)i, 0, 0, 0, 0, 1);
        shoot("empty", 0, 1);
    } else {
        load(&shot, shot_path("empty", 0, 1));
        CHECK(differing(&shot, &refs[0][1], 0) > 5000);
        eng_quit();
    }
    frame++;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_skin <pak> <output dir> [--validate]\n"); return 2; }
    pak = argv[1];
    dir = argv[2];
    const eng_desc desc = {
        .title = "engine-asm skin test", .width = 960, .height = 540,
        .flags = ENG_FX | ENG_HEADLESS | (argc > 3 && !strcmp(argv[3], "--validate") ? ENG_VALIDATION : 0),
        .init = on_init, .update = on_update,
    };
    const int rc = eng_run(&desc);
    /* No growth: ids and vertices stay near what is alive at once, plus what rests and what the holes cost */
    CHECK(most_ids <= WITNESSES + DECOYS + SLOTS + (IN_FLIGHT + 1) * (OPS + WITNESSES + DECOYS));
    CHECK(reach <= 2 * peak_churn);
    printf("%ld copies made, %ld destroyed, %ld poses, %d checks. The churn used %u ids and %u vertices at most, with up to %ld vertices alive, "
           "and took %.2f us a call; 10000 copies made and destroyed within one frame took %.1f ms\n",
           made, destroyed, posed, checks, most_ids, reach, peak_churn, (double)op_ns * 1e-3 / (double)churn_calls, (double)flush_ns * 1e-6);
    printf("skin test: %s\n", rc || failures ? "FAIL" : "ok");
    return rc || failures;
}
