#include "app/visual.h"
#include <stdlib.h>

enum { MAX_PARTS = 64, RIG_POOL = 256, CELLS = 64, CELL_COUNT = CELLS * CELLS };
#define CELL_SIZE (2 * WORLD_HALF / CELLS)

/* --- instance slots --- */
static eng_scene *scene;
static u32 top, used;
static u32 *free_list[MAX_PARTS + 1];
static u32 free_count[MAX_PARTS + 1], free_cap[MAX_PARTS + 1];

typedef struct pooled { u16 model; u8 busy; u32 meshes[MAX_PARTS]; } pooled;
static pooled pool[RIG_POOL];
static int pool_count;

void vis_init(void) { scene = eng_scene_get(); }

static void hide(u32 base, u32 n) {
    for (u32 i = base; i < base + n; i++) scene->mesh[i] = ENG_NO_MESH;
    eng_scene_touch(base, n, 0);
}

void vis_reset(void) {
    if (top) hide(0, top);
    top = used = 0;
    scene->count = 0;
    memset(free_count, 0, sizeof free_count);
    for (int i = 0; i < pool_count; i++) pool[i].busy = 0;
}

u32 vis_used(void) { return used; }

static u32 slots_alloc(u32 n) {
    if (free_count[n]) { used += n; return free_list[n][--free_count[n]]; }
    if (top + n > scene->capacity) return NONE32;
    const u32 base = top;
    top += n;
    used += n;
    scene->count = top;
    return base;
}

static void slots_free(u32 base, u32 n) {
    if (free_count[n] == free_cap[n]) {
        free_cap[n] = free_cap[n] ? free_cap[n] * 2 : 1024;
        free_list[n] = realloc(free_list[n], free_cap[n] * sizeof(u32));
        if (!free_list[n]) die("out of memory");
    }
    free_list[n][free_count[n]++] = base;
    used -= n;
}

static void place(u32 i, vec3 pos, quat q, float scale) {
    scene->px[i] = pos.x; scene->py[i] = pos.y; scene->pz[i] = pos.z;
    scene->qx[i] = q.x; scene->qy[i] = q.y; scene->qz[i] = q.z; scene->qw[i] = q.w;
    scene->scale[i] = scale;
}

vis vis_create(int pak_model_index, vec3 pos, quat rot, float scale, u32 tint) {
    vis v = { 0 };
    if (pak_model_index < 0 || pak_model_index >= (int)g_assets.model_count) return v;
    const pak_model *m = &g_assets.models[pak_model_index];
    const u32 n = m->part_count < MAX_PARTS ? m->part_count : MAX_PARTS;
    if (!n) return v;
    const u32 base = slots_alloc(n);
    if (base == NONE32) return v;
    for (u32 i = 0; i < n; i++) {
        place(base + i, pos, rot, scale);
        scene->mesh[base + i] = g_assets.parts[m->first_part + i].mesh;
        scene->tint[base + i] = tint;
    }
    eng_scene_touch(base, n, 0);
    return (vis){ base, (u16)pak_model_index, (u16)n };
}

vis vis_create_content(int content_model, vec3 pos, float yaw, float scale, u32 tint) {
    if (content_model < 0 || content_model >= MAX_MODELS || g_assets.model_of[content_model] == NONE16) return (vis){ 0 };
    return vis_create(g_assets.model_of[content_model], pos, quat_yaw(yaw), scale, tint);
}

void vis_move(const vis *v, vec3 pos, quat rot, float scale) {
    if (!v->count) return;
    for (u32 i = 0; i < v->count; i++) place(v->base + i, pos, rot, scale);
    eng_scene_touch(v->base, v->count, 1);
}

void vis_tint(const vis *v, u32 tint) {
    if (!v->count || scene->tint[v->base] == tint) return;
    for (u32 i = 0; i < v->count; i++) scene->tint[v->base + i] = tint;
    eng_scene_touch(v->base, v->count, 0);
}

void vis_free(vis *v) {
    if (!v->count) return;
    hide(v->base, v->count);
    slots_free(v->base, v->count);
    v->count = 0;
}

/* --- characters --- */
static const char *const clip_names[CLIP_COUNT] = { "idle", "walk", "run", "attack", "hit", "die", "jump", "swing", "aim", "shoot", "crouch" };

int rig_create(rig *r, int model, u32 tint) {
    *r = (rig){ .slot = -1, .fade = 1 };
    r->v = vis_create(model, v3(0, -1000, 0), quat_yaw(0), 1, tint);
    if (!r->v.count) return -1;
    const pak_model *m = &g_assets.models[model];
    if (m->skeleton < 0) return 0;
    int slot = -1;
    for (int i = 0; i < pool_count; i++) if (!pool[i].busy && pool[i].model == model) { slot = i; break; }
    if (slot < 0 && pool_count < RIG_POOL) {
        pooled p = { .model = (u16)model };
        for (u32 i = 0; i < r->v.count; i++) {
            const pak_part *part = &g_assets.parts[m->first_part + i];
            p.meshes[i] = part->skin_first == NONE32 ? NONE32 : eng_skin_create(part->mesh, part->skin_first, part->vertex_count);
            if (part->skin_first != NONE32 && p.meshes[i] == ENG_NO_MESH) return 0;   /* stays in its bind pose */
        }
        slot = pool_count++;
        pool[slot] = p;
    }
    if (slot < 0) return 0;
    pool[slot].busy = 1;
    r->slot = slot;
    for (u32 i = 0; i < r->v.count; i++) if (pool[slot].meshes[i] != NONE32) scene->mesh[r->v.base + i] = pool[slot].meshes[i];
    eng_scene_touch(r->v.base, r->v.count, 0);
    return 0;
}

void rig_free(rig *r) {
    if (r->slot >= 0) pool[r->slot].busy = 0;
    r->slot = -1;
    vis_free(&r->v);
}

static void rig_place(const rig *r, vec3 pos, quat rot, float scale) {
    const pak_model *m = &g_assets.models[r->v.model];
    for (u32 i = 0; i < r->v.count; i++) {
        const pak_part *part = &g_assets.parts[m->first_part + i];
        if (part->skin_first == NONE32 && part->bone != NONE32 && m->skeleton >= 0) {
            const bone_pose b = pose_rigid(m->skeleton, part->bone % MAX_BONES_PER_RIG, r->global);
            place(r->v.base + i, v3_add(pos, v3_mul(quat_rotate(rot, b.pos), scale)), quat_mul(rot, b.rot), scale * b.scale);
        } else place(r->v.base + i, pos, rot, scale);
    }
    eng_scene_touch(r->v.base, r->v.count, 1);
}

static void rig_pose(const rig *r, int driver, const bone_pose *global) {
    if (r->slot < 0) return;
    const pak_model *m = &g_assets.models[r->v.model];
    static float matrices[MAX_BONES_PER_RIG * 12];
    pose_matrices(m->skeleton, driver, global, matrices);
    u32 meshes[MAX_PARTS], n = 0;
    for (u32 i = 0; i < r->v.count; i++) if (pool[r->slot].meshes[i] != NONE32) meshes[n++] = pool[r->slot].meshes[i];
    if (n) eng_skin_pose(meshes, n, matrices, g_assets.skeletons[m->skeleton].bone_count);
}

static const pak_clip *find_clip(int skeleton, int clip) {
    const pak_clip *c = skeleton_clip(skeleton, clip_names[clip]);
    if (!c && clip == CLIP_SWING) c = skeleton_clip(skeleton, "attack");
    return c ? c : skeleton_clip(skeleton, "idle");
}

void rig_update(rig *r, int clip, float time, float dt, vec3 pos, quat rot, float scale, int pose) {
    if (!r->v.count) return;
    const int skeleton = g_assets.models[r->v.model].skeleton;
    if (skeleton < 0) { rig_place(r, pos, rot, scale); return; }
    if (clip != r->clip) { r->last_clip = r->clip; r->last_time = r->time; r->clip = clip; r->time = 0; r->fade = 0; }
    r->time = time >= 0 ? time : r->time + dt;
    r->last_time += dt;
    r->fade = minf(1, r->fade + dt / 0.18f);
    if (pose) {
        bone_pose local[MAX_BONES_PER_RIG], other[MAX_BONES_PER_RIG];
        pose_sample(skeleton, find_clip(skeleton, r->clip), r->time, local);
        if (r->fade < 1) {
            pose_sample(skeleton, find_clip(skeleton, r->last_clip), r->last_time, other);
            pose_blend(local, other, (int)g_assets.skeletons[skeleton].bone_count, 1 - r->fade);
        }
        pose_global(skeleton, local, r->global);
        rig_pose(r, skeleton, r->global);
    }
    rig_place(r, pos, rot, scale);
}

void rig_follow(rig *r, const rig *leader, vec3 pos, quat rot, float scale) {
    if (!r->v.count || !leader->v.count) return;
    const int own = g_assets.models[r->v.model].skeleton, lead = g_assets.models[leader->v.model].skeleton;
    if (own >= 0 && lead >= 0) {
        const pak_skeleton *s = &g_assets.skeletons[own];
        for (u32 i = 0; i < s->bone_count; i++)
            r->global[i] = leader->global[own == lead ? (int)i : maxi(skeleton_bone(lead, g_assets.bones[s->first_bone + i].name), 0)];
        rig_pose(r, own, r->global);
    }
    rig_place(r, pos, rot, scale);
}

int rig_bone(const rig *r, const char *name, vec3 pos, quat rot, float scale, vec3 *out_pos, quat *out_rot) {
    if (!r->v.count) return -1;
    const int bone = skeleton_bone(g_assets.models[r->v.model].skeleton, name);
    if (bone < 0) return -1;
    *out_pos = v3_add(pos, v3_mul(quat_rotate(rot, r->global[bone].pos), scale));
    *out_rot = quat_mul(rot, r->global[bone].rot);
    return 0;
}

/* --- streaming --- */
typedef enum static_kind { STATIC_PROP, STATIC_NODE, STATIC_KINDS } static_kind;
enum { RINGS = 3 };                                            /* by size: small things disappear sooner */
static const float ring_reach[RINGS] = { 0.16f, 0.5f, 1.0f };  /* share of the view distance */

static u32 *cell_first[STATIC_KINDS][RINGS];                   /* CELL_COUNT + 1 starts into cell_items */
static u32 *cell_items[STATIC_KINDS][RINGS];
static u8 loaded[RINGS][CELL_COUNT];
static vis *node_vis, *prop_vis;
static u8 *node_ring;
static const sim *world;

static int cell_of(vec3 p) {
    const int x = clampi((int)((p.x + WORLD_HALF) / CELL_SIZE), 0, CELLS - 1), z = clampi((int)((p.z + WORLD_HALF) / CELL_SIZE), 0, CELLS - 1);
    return z * CELLS + x;
}

static int ring_of(int model, float scale) {
    const float size = world->c->models[model].radius * scale;
    return size < 0.9f ? 0 : size < 3.0f ? 1 : 2;
}

static vis node_create(u32 i) {
    const node_spawn *n = &world->layout->nodes[i];
    const node_def *d = &world->c->nodes[n->type];
    const int gone = world->nodes[i].gone;
    if (gone && d->stump_model == NONE16) return (vis){ 0 };
    /* Slight colour variation keeps forests from looking stamped */
    const u32 h = hash_u32(i * 7919 + 13);
    const u32 r = 226 + (h & 29), g = 226 + (h >> 5 & 29), b = 222 + (h >> 10 & 29);
    return vis_create_content(gone ? d->stump_model : d->model, n->pos, n->yaw, n->scale, 0x80000000u | b << 16 | g << 8 | r);
}

static void bucket(static_kind kind, int ring, u32 count, const u8 *rings, const u16 *cells) {
    u32 *first = cell_first[kind][ring] = realloc(cell_first[kind][ring], (CELL_COUNT + 1) * sizeof(u32));
    u32 *items = cell_items[kind][ring] = realloc(cell_items[kind][ring], (count + 1) * sizeof(u32));
    if (!first || !items) die("out of memory");
    memset(first, 0, (CELL_COUNT + 1) * sizeof(u32));
    for (u32 i = 0; i < count; i++) if (rings[i] == ring) first[cells[i] + 1]++;
    for (int i = 0; i < CELL_COUNT; i++) first[i + 1] += first[i];
    for (u32 i = 0; i < count; i++) if (rings[i] == ring) items[first[cells[i]]++] = i;
    for (int i = CELL_COUNT; i > 0; i--) first[i] = first[i - 1];
    first[0] = 0;
}

void stream_reset(const sim *s) {
    world = s;
    memset(loaded, 0, sizeof loaded);
    if (!node_vis) {
        node_vis = calloc(MAX_NODES, sizeof *node_vis);
        prop_vis = calloc(MAX_PROPS, sizeof *prop_vis);
        node_ring = calloc(MAX_NODES, 1);
        if (!node_vis || !prop_vis || !node_ring) die("out of memory");
    }
    memset(node_vis, 0, MAX_NODES * sizeof *node_vis);
    memset(prop_vis, 0, MAX_PROPS * sizeof *prop_vis);
    if (!s) return;
    static u8 rings[MAX_NODES];
    static u16 cells[MAX_NODES];
    const world_layout *l = s->layout;
    for (int i = 0; i < l->node_count; i++) {
        rings[i] = (u8)ring_of(s->c->nodes[l->nodes[i].type].model, l->nodes[i].scale);
        cells[i] = (u16)cell_of(l->nodes[i].pos);
        node_ring[i] = rings[i];
    }
    for (int r = 0; r < RINGS; r++) bucket(STATIC_NODE, r, (u32)l->node_count, rings, cells);
    for (int i = 0; i < l->prop_count; i++) {
        rings[i] = (u8)ring_of(l->props[i].model, l->props[i].scale);
        cells[i] = (u16)cell_of(l->props[i].pos);
    }
    for (int r = 0; r < RINGS; r++) bucket(STATIC_PROP, r, (u32)l->prop_count, rings, cells);
}

static void cell_set(int ring, int cell, int on) {
    loaded[ring][cell] = (u8)on;
    const u32 *f = cell_first[STATIC_NODE][ring];
    for (u32 i = f[cell]; i < f[cell + 1]; i++) {
        const u32 n = cell_items[STATIC_NODE][ring][i];
        if (on) node_vis[n] = node_create(n); else vis_free(&node_vis[n]);
    }
    f = cell_first[STATIC_PROP][ring];
    for (u32 i = f[cell]; i < f[cell + 1]; i++) {
        const u32 n = cell_items[STATIC_PROP][ring][i];
        const prop *p = &world->layout->props[n];
        if (on) prop_vis[n] = vis_create_content(p->model, p->pos, p->yaw, p->scale, TINT_DEFAULT); else vis_free(&prop_vis[n]);
    }
}

void stream_update(const sim *s, vec3 eye, float distance, int everything) {
    if (world != s) return;
    int budget = everything ? 1 << 30 : 24;
    for (int ring = 0; ring < RINGS; ring++) {
        const float reach = distance * ring_reach[ring];
        for (int z = 0; z < CELLS; z++) for (int x = 0; x < CELLS; x++) {
            const float x0 = (float)x * CELL_SIZE - WORLD_HALF, z0 = (float)z * CELL_SIZE - WORLD_HALF;
            const float dx = maxf(maxf(x0 - eye.x, eye.x - x0 - CELL_SIZE), 0), dz = maxf(maxf(z0 - eye.z, eye.z - z0 - CELL_SIZE), 0);
            const float d2 = dx * dx + dz * dz;
            const int cell = z * CELLS + x, is = loaded[ring][cell];
            /* Some slack, or walking along a border would load and drop the same cells */
            const int want = d2 < reach * reach || (is && d2 < (reach + 32) * (reach + 32));
            if (want == is) continue;
            if (budget-- <= 0) return;
            cell_set(ring, cell, want);
        }
    }
}

void stream_node_changed(u32 node) {
    if (!world || !loaded[node_ring[node]][cell_of(world->layout->nodes[node].pos)]) return;
    vis_free(&node_vis[node]);
    node_vis[node] = node_create(node);
}
