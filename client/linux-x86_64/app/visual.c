#include "app/visual.h"
#include "core/cvar.h"
#include <stdio.h>
#include <stdlib.h>

enum { MAX_PARTS = 64, RIG_POOL = 2048, CELLS = 64, CELL_COUNT = CELLS * CELLS };
#define CELL_SIZE (2 * WORLD_HALF / CELLS)

/* --- instance slots --- */
static eng_scene *scene;
static u32 top, used;
static u32 *free_list[MAX_PARTS + 1];
static u32 free_count[MAX_PARTS + 1], free_cap[MAX_PARTS + 1];

/* The private copies one rig has, by part. The engine makes one in well under a microsecond and takes it back
 * as fast, so none are kept for later: what a rig gives up is room for the next at once */
typedef struct pooled { u8 busy, parts, fresh; u32 meshes[MAX_PARTS]; } pooled;   /* fresh: its copies may be without a pose */
static pooled pool[RIG_POOL];
static u32 copies_made, copies_given, left_out, in_bind_pose;
static u64 pool_ns;                                           /* spent making and giving back */
enum { CHURN_MAX = 512 };
static rig churn_rigs[CHURN_MAX];                             /* see vis_pool_churn */
static u8 churn_on[CHURN_MAX];
static u32 churn_state = 1;

static void pooled_give(pooled *p) {
    const u64 t0 = eng_time_ns();
    for (u32 i = 0; i < p->parts; i++) if (p->meshes[i] != NONE32) { eng_skin_destroy(p->meshes[i]); copies_given++; }
    p->busy = 0;
    pool_ns += eng_time_ns() - t0;
}

/* The rig whose bones went to the engine last. Clothes on the same skeleton take those, see eng_skin_pose */
static const rig *sent;

/* Whether its copies have no pose yet: just made, or the frame had too many. They draw nothing until then, so the
 * rig must not wait for its turn: rig_step and rig_follow pose it at once. `sent` is of an earlier frame when the
 * engine has no bones of this one, and then there is nothing to share */
static int rig_fresh(const rig *r) {
    if (!r->v.count || r->slot < 0 || !pool[r->slot].fresh) return 0;
    pooled *p = &pool[r->slot];
    u32 i = 0;
    while (i < p->parts && p->meshes[i] == NONE32) i++;
    if (i == p->parts || eng_skin_posed(p->meshes[i])) { p->fresh = 0; return 0; }
    eng_skin_usage u;
    eng_skin_usage_get(&u);
    if (!u.bones) sent = 0;
    return 1;
}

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
    for (int i = 0; i < RIG_POOL; i++) if (pool[i].busy) pooled_give(&pool[i]);   /* of rigs nobody freed */
    memset(churn_on, 0, sizeof churn_on);
}

u32 vis_used(void) { return used; }

static void slots_free(u32 base, u32 n);
static u32 slots_alloc(u32 n) {
    if (free_count[n]) { used += n; return free_list[n][--free_count[n]]; }
    if (top + n > scene->capacity) {                           /* full: cut a longer free block in two */
        for (u32 k = n + 1; k <= MAX_PARTS; k++) if (free_count[k]) {
            const u32 base = free_list[k][--free_count[k]];
            used += k;
            slots_free(base + n, k - n);
            return base;
        }
        return NONE32;
    }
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

void vis_tint_part(const vis *v, u32 part, u32 tint) {
    if (part >= v->count || scene->tint[v->base + part] == tint) return;
    scene->tint[v->base + part] = tint;
    eng_scene_touch(v->base + part, 1, 0);
}

void vis_free(vis *v) {
    if (!v->count) return;
    hide(v->base, v->count);
    slots_free(v->base, v->count);
    v->count = 0;
}

/* --- characters --- */
static const char *const clip_names[CLIP_COUNT] = { "idle", "walk", "run", "attack", "hit", "die", "jump", "swing", "aim", "shoot", "crouch" };

void vis_pool_print(void) {
    int rigs = 0;
    for (int i = 0; i < RIG_POOL; i++) rigs += pool[i].busy;
    eng_skin_usage u;
    eng_skin_usage_get(&u);
    char line[360];
    snprintf(line, sizeof line, "pool: %d rigs of %d; %u copies of %u, %u of %u cut-out, %u not posed yet, none kept idle; %.1f of %.1f MB, longest free run %.1f MB of %u; "
             "%u ids resting, waited for %u times; so far %u made, %u given back in %.2f ms, %u parts left out, %u in bind pose",
             rigs, RIG_POOL, u.copies, u.copy_limit, u.cutouts, u.cutout_limit, u.unposed, (double)u.vertices * 32e-6, (double)u.vertex_limit * 32e-6,
             (double)u.largest_free * 32e-6, u.free_ranges, u.resting, u.waits, copies_made, copies_given, (double)pool_ns * 1e-6, left_out, in_bind_pose);
    console_print("%s", line);
    log_msg("%s", line);                                        /* for scripts without a screen */
}

/* For measuring: `count` dressed parts nobody sees, about a third of them other ones with every call. They come and
 * go between the people's copies as the clothes of players who change do */
void vis_pool_churn(int count, u32 seed) {
    if (seed) churn_state = seed;
    for (int i = 0; i < CHURN_MAX; i++) {
        churn_state = hash_u32(churn_state + (u32)i);
        if (churn_on[i] && (i >= count || churn_state % 3 == 0)) { rig_free(&churn_rigs[i]); churn_on[i] = 0; }
        if (churn_on[i] || i >= count) continue;
        u32 model = 0;
        for (u32 tries = 0; tries < 64; tries++) {
            model = hash_u32(churn_state + tries * 77) % g_assets.model_count;
            if (g_assets.models[model].skeleton >= 0) break;
        }
        if (g_assets.models[model].skeleton >= 0 && !rig_create(&churn_rigs[i], (int)model, TINT_DEFAULT)) churn_on[i] = 1;
    }
}

/* The engine has no room, see eng_skin_usage. Clothes and hair that cannot move are not drawn: they would stand
 * around the walking body like a statue */
static void no_copy(const rig *r, u32 part) {
    const char *name = g_assets.models[r->v.model].name;
    if (!left_out && !in_bind_pose) log_msg("no skinned copy left for %s, see `pool`", name);
    if (strncmp(name, "wear_", 5) && strncmp(name, "hair_", 5)) { in_bind_pose++; return; }
    scene->mesh[r->v.base + part] = ENG_NO_MESH;
    left_out++;
}

int rig_create(rig *r, int model, u32 tint) {
    *r = (rig){ .slot = -1, .fade = 1 };
    r->v = vis_create(model, v3(0, -1000, 0), quat_yaw(0), 1, tint);
    if (!r->v.count) return -1;
    const pak_model *m = &g_assets.models[model];
    if (m->skeleton < 0) return 0;
    int slot = 0;
    while (slot < RIG_POOL && pool[slot].busy) slot++;
    if (slot == RIG_POOL) {
        for (u32 i = 0; i < r->v.count; i++) if (g_assets.parts[m->first_part + i].skin_first != NONE32) no_copy(r, i);
        eng_scene_touch(r->v.base, r->v.count, 0);
        return 0;
    }
    const u64 t0 = eng_time_ns();
    pooled *p = &pool[slot];
    p->busy = 1;
    p->parts = (u8)r->v.count;
    p->fresh = 1;
    r->slot = slot;
    for (u32 i = 0; i < r->v.count; i++) {
        const pak_part *part = &g_assets.parts[m->first_part + i];
        p->meshes[i] = NONE32;
        if (part->skin_first == NONE32) continue;
        const u32 id = eng_skin_create(part->mesh, part->skin_first, part->vertex_count);
        if (id == ENG_NO_MESH) { no_copy(r, i); continue; }
        copies_made++;
        p->meshes[i] = scene->mesh[r->v.base + i] = id;
    }
    pool_ns += eng_time_ns() - t0;
    eng_scene_touch(r->v.base, r->v.count, 0);
    return 0;
}

int rig_leave_out(rig *r, u64 parts) {
    const u64 changed = r->out ^ parts;
    if (!changed || !r->v.count) return 0;
    int back = 0;
    const pak_part *all = &g_assets.parts[g_assets.models[r->v.model].first_part];
    pooled *p = r->slot >= 0 ? &pool[r->slot] : 0;
    for (u32 i = 0; i < r->v.count; i++) {
        if (!(changed >> i & 1)) continue;
        u32 *mesh = &scene->mesh[r->v.base + i];
        const int posed = all[i].skin_first != NONE32;
        if (parts >> i & 1) {
            *mesh = ENG_NO_MESH;
            if (posed && p && p->meshes[i] != NONE32) { eng_skin_destroy(p->meshes[i]); p->meshes[i] = NONE32; copies_given++; }
            continue;
        }
        *mesh = all[i].mesh;
        if (!posed) continue;
        const u32 id = p ? eng_skin_create(all[i].mesh, all[i].skin_first, all[i].vertex_count) : ENG_NO_MESH;
        if (id == ENG_NO_MESH) { no_copy(r, i); continue; }
        copies_made++;
        p->meshes[i] = *mesh = id;
        back = 1;
    }
    r->out = parts;
    eng_scene_touch(r->v.base, r->v.count, 0);
    return back;
}

void rig_free(rig *r) {
    if (r->slot >= 0 && pool[r->slot].busy) pooled_give(&pool[r->slot]);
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

/* Whether a skeleton begins with all bones of another, as the coat's does with the body's */
static int begins_with(int skeleton, int with) {
    static u8 known[MAX_SKELETONS][MAX_SKELETONS];              /* 1 no, 2 yes */
    u8 *k = &known[skeleton][with];
    if (*k) return *k == 2;
    const pak_skeleton *a = &g_assets.skeletons[skeleton], *b = &g_assets.skeletons[with];
    int same = a->bone_count >= b->bone_count;
    for (u32 i = 0; same && i < b->bone_count; i++) {
        const pak_bone *x = &g_assets.bones[a->first_bone + i], *y = &g_assets.bones[b->first_bone + i];
        same = !strcmp(x->name, y->name) && !memcmp(x->inverse_bind, y->inverse_bind, sizeof x->inverse_bind);
    }
    *k = same ? 2 : 1;
    return same;
}

static void rig_pose(const rig *r, int driver, const bone_pose *global, const rig *leader) {
    const int share = leader && leader == sent;
    if (!share) sent = 0;
    if (r->slot < 0) return;
    const pak_model *m = &g_assets.models[r->v.model];
    u32 meshes[MAX_PARTS], n = 0;
    for (u32 i = 0; i < r->v.count; i++) if (pool[r->slot].meshes[i] != NONE32) meshes[n++] = pool[r->slot].meshes[i];
    if (!n) return;
    if (share) { eng_skin_pose(meshes, n, 0, 0); return; }
    static float matrices[MAX_BONES_PER_RIG * 12];
    pose_matrices(m->skeleton, driver, global, matrices);
    eng_skin_pose(meshes, n, matrices, g_assets.skeletons[m->skeleton].bone_count);
    if (driver == m->skeleton) sent = leader ? leader : r;
}

static const pak_clip *find_clip(int skeleton, int clip) {
    const pak_clip *c = skeleton_clip(skeleton, clip_names[clip]);
    if (!c && clip == CLIP_SWING) c = skeleton_clip(skeleton, "attack");
    return c ? c : skeleton_clip(skeleton, "idle");
}

void gait_follow(rig_motion *m, gait_ease *e, vec3 vel, float yaw, float hp, float dt) {
    if (dt <= 0) return;
    if (!e->known) { e->known = 1; e->yaw = yaw; e->hp = hp; }
    const float ease = 1 - expf(-dt * 9), slow = 1 - expf(-dt * 6);
    const vec3 ahead = look_dir(yaw, 0);
    const float forward = v3_dot(vel, v3(ahead.x, 0, ahead.z)), right = vel.z * ahead.x - vel.x * ahead.z;
    const float pace = minf(sqrtf(vel.x * vel.x + vel.z * vel.z), m->run * 1.3f);
    /* Legs go where the body goes, backwards past the shoulder */
    float side = pace > 0.3f ? atan2f(-right, forward) : 0, way = 1;
    if (!m->flying && fabsf(side) > 1.9f) { side = remainderf(side + PI_F, 2 * PI_F); way = -1; }
    e->spin = lerpf(e->spin, clampf(remainderf(yaw - e->yaw, 2 * PI_F) / dt, -7, 7), ease);
    e->yaw = yaw;
    m->fwd = forward; m->right = right; m->spin = e->spin;
    /* Turning on the spot takes steps too */
    e->speed = lerpf(e->speed, way * (m->flying ? clampf(forward, 0, pace) : maxf(pace, fabsf(e->spin) * 0.3f)), ease);
    m->speed = e->speed;
    m->heading = lerpf(m->heading, clampf(side, -1.3f, 1.3f), slow);
    m->bend = clampf(e->spin * 0.07f, -0.3f, 0.3f);
    /* Every wound shows, also those that do not stagger */
    if (hp < e->hp - 0.5f) e->shock = 1;
    e->hp = hp;
    e->shock *= expf(-dt * 7);
    const float jolt = e->shock * sinf(e->shock * PI_F), odd = (int)(hp * 7) & 1 ? 1.0f : -1.0f;
    m->flinch = v3(0.3f * jolt, 0.22f * jolt * odd, 0.16f * jolt * odd);
}

/* Shares of walk and run at a speed, the rest is standing */
static void gait(const rig_motion *m, float *walk, float *run) {
    const float v = fabsf(m->speed);
    *run = smoothf(m->walk * 1.2f, m->walk + (m->run - m->walk) * 0.6f, v);
    *walk = m->flying ? smoothf(0, m->walk, v) : smoothf(0.05f, m->walk * 0.6f, v);
}

static void gait_advance(rig *r, int skeleton, float dt) {
    const rig_motion *m = &r->motion;
    const pak_clip *walk = find_clip(skeleton, CLIP_WALK), *run = find_clip(skeleton, CLIP_RUN);
    if (!walk || !run) return;
    const float tw = maxf((float)walk->frame_count / 30, 0.1f), tr = maxf((float)run->frame_count / 30, 0.1f);
    float moving, running;
    gait(m, &moving, &running);
    /* A cycle covers this much ground */
    const float stride = lerpf(m->walk * tw, m->run * tr, running) * maxf(moving, 0.35f), period = lerpf(tw, tr, running);
    const float rate = m->flying ? 1 / period : clampf(m->speed / stride, -1.7f / period, 1.7f / period);
    r->phase += rate * dt;
    r->phase -= floorf(r->phase);
}

/* One clip, or the blend of standing, walking and running */
static void rig_sample(const rig *r, int skeleton, int clip, float time, bone_pose *local) {
    const int bones = (int)g_assets.skeletons[skeleton].bone_count;
    if (r->motion.walk <= 0 || clip > CLIP_RUN) { pose_sample(skeleton, find_clip(skeleton, clip), time, local); return; }
    float walk, run;
    gait(&r->motion, &walk, &run);
    bone_pose other[MAX_BONES_PER_RIG];
    const pak_clip *w = find_clip(skeleton, CLIP_WALK), *f = find_clip(skeleton, CLIP_RUN), *idle = find_clip(skeleton, CLIP_IDLE);
    int any = 0;
    if (w && walk > 0 && run < 1) { pose_sample(skeleton, w, r->phase * (float)w->frame_count / 30, local); any = 1; }
    if (f && walk > 0 && run > 0) {
        pose_sample(skeleton, f, r->phase * (float)f->frame_count / 30, any ? other : local);
        if (any) pose_blend(local, other, bones, run);
        any = 1;
    }
    if (walk < 1 || !any) {
        /* Rotors turn as one, everything else breathes at its own pace */
        const float t = r->motion.flying && idle ? r->phase * (float)idle->frame_count / 30 : time;
        bone_pose *still = any ? other : local, tense[MAX_BONES_PER_RIG];
        pose_sample(skeleton, idle, t, still);
        /* Nothing stands around in front of what it is about to bite */
        const pak_clip *threat = r->motion.fight > 0.01f ? skeleton_clip(skeleton, "threat") : 0;
        if (threat) { pose_sample(skeleton, threat, time, tense); pose_blend(still, tense, bones, smoothf(0, 1, r->motion.fight)); }
        if (any) pose_blend(local, other, bones, 1 - walk);
    }
    if (r->motion.crouch > 0.01f) {
        /* Low steps are half a step */
        pose_sample(skeleton, find_clip(skeleton, CLIP_CROUCH), time, other);
        pose_blend(local, other, bones, r->motion.crouch * (1 - 0.45f * walk));
    }
}

/* People keep walking while their arms do something else */
static void legs_walk(const rig *r, int skeleton, bone_pose *local) {
    const float share = smoothf(0.25f, 0.8f, fabsf(r->motion.speed));
    if (r->motion.walk <= 0 || r->motion.flying || share <= 0 || skeleton_bone(skeleton, "hips") != 0) return;
    static const char *const names[] = { "hips", "upper_leg_l", "lower_leg_l", "foot_l", "toe_l", "upper_leg_r", "lower_leg_r", "foot_r", "toe_r" };
    bone_pose gait_pose[MAX_BONES_PER_RIG];
    rig_sample(r, skeleton, CLIP_WALK, r->time, gait_pose);
    for (u32 i = 0; i < sizeof names / sizeof *names; i++) {
        const int b = skeleton_bone(skeleton, names[i]);
        if (b >= 0) pose_blend(&local[b], &gait_pose[b], 1, share);
    }
}

static quat quat_euler(float pitch, float yaw, float roll) {
    return quat_mul(quat_yaw(yaw), quat_mul(quat_axis(v3(1, 0, 0), pitch), quat_axis(v3(0, 0, 1), roll)));
}

/* Looking around, bending into curves and flinching on top of any clip. 0 = nothing to add */
static int rig_turns(const rig *r, int skeleton, quat *turns) {
    const rig_motion *m = &r->motion;
    if (m->walk <= 0 || r->clip == CLIP_DIE) return 0;
    for (u32 i = 0; i < g_assets.skeletons[skeleton].bone_count; i++) turns[i] = (quat){ 0, 0, 0, 1 };
    const int hips = skeleton_bone(skeleton, "hips"), spine = skeleton_bone(skeleton, "spine"), spine_b = skeleton_bone(skeleton, "spine_b"), chest = skeleton_bone(skeleton, "chest");
    const int neck = skeleton_bone(skeleton, "neck"), head = skeleton_bone(skeleton, "head"), gun = skeleton_bone(skeleton, "gun");
    /* People have two bones below the chest that share its turns */
    const float low = spine_b >= 0 ? 0.55f : 1, high = spine_b >= 0 ? 0.6f : 1, mid = 1 - high;
    const float pitch = m->flinch.x + m->aim, yaw = m->bend + m->flinch.y, roll = m->flinch.z;
    if (hips == 0 && spine > 0) { turns[hips] = quat_yaw(m->heading); turns[spine] = quat_yaw(-m->heading * low); }
    if (spine_b >= 0) turns[spine_b] = quat_mul(quat_euler(pitch * mid, yaw * mid, roll * mid), quat_yaw(-m->heading * (1 - low)));
    if (chest >= 0) turns[chest] = quat_euler(pitch * high, yaw * high, roll * high);
    if (m->arms != 0) {
        const int left = skeleton_bone(skeleton, "upper_arm_l"), right = skeleton_bone(skeleton, "upper_arm_r");
        if (left >= 0) turns[left] = quat_euler(m->arms, 0, 0);
        if (right >= 0) turns[right] = quat_euler(m->arms, 0, 0);
    }
    /* What the chest adds, the head takes back */
    if (neck >= 0) turns[neck] = quat_euler((m->look_pitch - m->flinch.x) * 0.45f, (m->look_yaw - m->bend) * 0.45f, 0);
    if (head >= 0) turns[head] = quat_euler(m->look_pitch * 0.55f, (m->look_yaw - m->bend) * 0.55f, 0);
    if (gun >= 0) turns[gun] = quat_euler(m->look_pitch, m->look_yaw, 0);
    return 1;
}

int rig_step(rig *r, int clip, float time, float dt, int pose) {
    if (!r->v.count) return 0;
    const int skeleton = g_assets.models[r->v.model].skeleton;
    if (skeleton < 0) return 0;
    pose |= rig_fresh(r);
    if ((clip < 0 || r->motion.walk > 0) && rig_is_person(r)) return person_step(r, skeleton, clip, time, dt, pose);
    if (clip < 0) clip = CLIP_IDLE;
    if (r->motion.walk > 0) {
        if (clip <= CLIP_RUN) { clip = CLIP_IDLE; time = -1; }
        gait_advance(r, skeleton, dt);
    }
    if (clip != r->clip) { r->last_clip = r->clip; r->last_time = r->time; r->clip = clip; r->time = 0; r->fade = 0; }
    r->time = time >= 0 ? time : r->time + dt;
    r->last_time += dt;
    r->fade = minf(1, r->fade + dt / 0.18f);
    if (pose) {
        bone_pose local[MAX_BONES_PER_RIG], other[MAX_BONES_PER_RIG];
        rig_sample(r, skeleton, r->clip, r->time, local);
        if (r->clip == CLIP_ATTACK || r->clip == CLIP_HIT || (r->clip >= CLIP_SWING && r->clip <= CLIP_SHOOT)) legs_walk(r, skeleton, local);
        if (r->fade < 1) {
            rig_sample(r, skeleton, r->last_clip, r->last_time, other);
            pose_blend(local, other, (int)g_assets.skeletons[skeleton].bone_count, 1 - smoothf(0, 1, r->fade));
        }
        quat turns[MAX_BONES_PER_RIG];
        pose_global(skeleton, local, rig_turns(r, skeleton, turns) ? turns : 0, r->global);
    }
    return pose;
}

void rig_show(rig *r, vec3 pos, quat rot, float scale, int posed) {
    if (!r->v.count) return;
    if (posed) rig_pose(r, g_assets.models[r->v.model].skeleton, r->global, 0);
    rig_place(r, pos, rot, scale);
}

void rig_update(rig *r, int clip, float time, float dt, vec3 pos, quat rot, float scale, int pose) {
    const int folk = r->v.count && r->motion.walk > 0 && rig_is_person(r);
    if (folk) person_near(r, clip, pos);
    const int posed = rig_step(r, clip, time, dt, pose);
    if (folk && posed) rig_ground(r, pos, rot, scale, 0.033f);
    rig_show(r, pos, rot, scale, posed);
}

void rig_apply(rig *r, const bone_pose *local, vec3 pos, quat rot, float scale) {
    if (!r->v.count) return;
    const int skeleton = g_assets.models[r->v.model].skeleton;
    if (skeleton >= 0) { pose_global(skeleton, local, 0, r->global); rig_pose(r, skeleton, r->global, 0); }
    rig_place(r, pos, rot, scale);
}

void rig_follow(rig *r, const rig *leader, vec3 pos, quat rot, float scale, int pose) {
    if (pose || rig_fresh(r)) rig_follow_turned(r, leader, 0, pos, rot, scale);
    else if (r->v.count && leader->v.count) rig_place(r, pos, rot, scale);
}

void rig_follow_turned(rig *r, const rig *leader, const quat *turns, vec3 pos, quat rot, float scale) {
    if (!r->v.count || !leader->v.count) return;
    const int own = g_assets.models[r->v.model].skeleton, lead = g_assets.models[leader->v.model].skeleton;
    if (own >= 0 && lead >= 0) {
        const pak_skeleton *s = &g_assets.skeletons[own];
        for (u32 i = 0; i < s->bone_count; i++) {
            const pak_bone *b = &g_assets.bones[s->first_bone + i];
            const int from = own == lead ? (int)i : skeleton_bone(lead, b->name);
            if (from >= 0 || b->parent < 0) { r->global[i] = leader->global[maxi(from, 0)]; continue; }
            const bone_pose *p = &r->global[b->parent];
            r->global[i] = (bone_pose){ v3_add(p->pos, v3_mul(quat_rotate(p->rot, v3(b->pos[0], b->pos[1], b->pos[2])), p->scale)), turns ? quat_mul(p->rot, turns[i]) : p->rot, p->scale };
        }
        rig_pose(r, own, r->global, own == lead && !turns ? leader : 0);
        if (turns && sent == r && begins_with(own, lead)) sent = leader;    /* the leader and the rest can take these */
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
enum { RINGS = 4, RING_WOOD = 3 };                             /* by size: small things disappear sooner. The last: the trees of the woods */
static const float ring_reach[RINGS] = { 0.16f, 0.5f, 1.0f, 1.0f };  /* share of the view distance */
#define WOOD_REACH 560                                         /* the woods and the undergrowth between them end together */
static_assert(2 * (int)WORLD_HALF / CELLS == DECOR_CELL, "the layout makes its trees from the squares the decoration is drawn in");

enum { DECOR_SETS = 2, DECOR_MAX = 384, DECOR_SLOTS = 36000 };                      /* young trees and bushes, small things */
typedef struct spot { float x, z; } spot;
typedef struct decor_cell { u8 loaded; u16 count; vis *v; spot *at; } decor_cell;
static decor_cell decor_cells[DECOR_SETS][CELL_COUNT];
static int decor_model[DECOR_COUNT], ivy_model;
static int car_model = -1, car_looks[4];
static u32 decor_used;                                         /* instances, bounded so that decoration never crowds out the game */
static u32 *cell_first[STATIC_KINDS][RINGS];                   /* CELL_COUNT + 1 starts into cell_items */
static u32 *cell_items[STATIC_KINDS][RINGS];
static u8 loaded[RINGS][CELL_COUNT];
static vis *node_vis, *prop_vis;
static u8 node_down[MAX_NODES];   /* felled by an event the node's state has not caught up with */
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

static u32 plant_tint(u32 h) {
    /* Slight colour variation keeps woods from looking stamped, a few plants are withering */
    const int dry = (h >> 16 & 15) < 3 ? 30 : 0;
    const u32 r = 222 + (h & 31), g = 222 + (h >> 5 & 31) - (u32)dry, b = 218 + (h >> 10 & 31) - (u32)dry * 2;
    return 0x80000000u | b << 16 | g << 8 | r;
}

/* Slight colour variation keeps forests from looking stamped. The woods keep the colours they had as undergrowth, a
 * few of them withering, which no stump does */
static u32 node_tint(u32 i, int stump) {
    const u32 h = hash_u32(i * 7919 + 13);
    const u32 r = 226 + (h & 29), g = 226 + (h >> 5 & 29), b = 222 + (h >> 10 & 29);
    return node_ring[i] == RING_WOOD && !stump ? plant_tint(h) : 0x80000000u | b << 16 | g << 8 | r;
}
u32 stream_node_tint(u32 i) { return node_tint(i, 0); }
static vis node_create(u32 i) {
    const node_spawn *n = &world->layout->nodes[i];
    const node_def *d = &world->c->nodes[n->type];
    const int gone = world->nodes[i].gone || node_down[i];
    if (gone && (d->stump_model == NONE16 || world->nodes[i].gone == NODE_CLEARED)) return (vis){ 0 };
    const u16 model = gone ? d->stump_model : d->model;
    if (model >= MAX_MODELS || g_assets.model_of[model] == NONE16) return (vis){ 0 };
    const prop lies = { .yaw = n->yaw, .up = model == d->model ? node_up(world->ground, n, world->c) : v3(0, 1, 0) };
    return vis_create(g_assets.model_of[model], n->pos, prop_turn(&lies), n->scale, node_tint(i, gone));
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
    for (int k = 0; k < DECOR_SETS; k++) for (int i = 0; i < CELL_COUNT; i++) { decor_cell *d = &decor_cells[k][i]; free(d->v); free(d->at); *d = (decor_cell){ 0 }; }
    decor_used = 0;
    for (int i = 0; s && i < DECOR_COUNT; i++) decor_model[i] = content_find_model(s->c, decor_models[i]);
    ivy_model = s ? content_find_model(s->c, "deco_ivy") : -1;
    static const char *const looks[COUNT(car_looks)] = { "car_wreck", "deco_car_estate", "deco_car_burnt", "deco_car_red" };
    for (int i = 0; i < (int)COUNT(car_looks); i++) car_looks[i] = s ? content_find_model(s->c, looks[i]) : -1;
    car_model = car_looks[0];
    if (!node_vis) {
        node_vis = calloc(MAX_NODES, sizeof *node_vis);
        prop_vis = calloc(MAX_PROPS, sizeof *prop_vis);
        node_ring = calloc(MAX_NODES, 1);
        if (!node_vis || !prop_vis || !node_ring) die("out of memory");
    }
    memset(node_vis, 0, MAX_NODES * sizeof *node_vis);
    memset(node_down, 0, sizeof node_down);
    memset(prop_vis, 0, MAX_PROPS * sizeof *prop_vis);
    if (!s) return;
    static u8 rings[MAX_NODES];
    static u16 cells[MAX_NODES];
    const world_layout *l = s->layout;
    for (int i = 0; i < l->node_count; i++) {
        rings[i] = (u8)(i >= l->node_count - l->cave_nodes - l->wood_count && i < l->node_count - l->cave_nodes ? RING_WOOD : ring_of(s->c->nodes[l->nodes[i].type].model, l->nodes[i].scale));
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

/* Cars share a body to bump into, not their looks */
static int prop_look(const prop *p, u32 n) {
    if (p->model != car_model || car_model < 0) return p->model;
    const int look = car_looks[hash_u32(n * 2654435761u + 77) % COUNT(car_looks)];
    return look < 0 ? p->model : look;
}

static void cell_set(int ring, int cell, int on) {
    loaded[ring][cell] = (u8)on;
    const u32 *f = cell_first[STATIC_NODE][ring];
    for (u32 i = f[cell]; i < f[cell + 1]; i++) {
        const u32 n = cell_items[STATIC_NODE][ring][i];
        /* The woods count as the decoration they were: what is only to look at makes room for them */
        if (ring == RING_WOOD && !on) decor_used -= node_vis[n].count;
        if (on) node_vis[n] = node_create(n); else vis_free(&node_vis[n]);
        if (ring == RING_WOOD && on) decor_used += node_vis[n].count;
    }
    f = cell_first[STATIC_PROP][ring];
    for (u32 i = f[cell]; i < f[cell + 1]; i++) {
        const u32 n = cell_items[STATIC_PROP][ring][i];
        const prop *p = &world->layout->props[n];
        const int look = prop_look(p, n);
        if (!on) vis_free(&prop_vis[n]);
        else if (look >= 0 && look < MAX_MODELS && g_assets.model_of[look] != NONE16) prop_vis[n] = vis_create(g_assets.model_of[look], p->pos, prop_turn(p), p->scale, TINT_DEFAULT);
        else prop_vis[n] = (vis){ 0 };
    }
}

/* Creepers on the outside of ruined walls */
static int ivy(const prop *p, u32 seed, vis *v, spot *at, int n) {
    const model_def *m = &world->c->models[p->model];
    if (m->radius * p->scale < 3 || ivy_model < 0) return n;
    for (int i = 0; i < m->box_count && n < DECOR_MAX; i++) {
        const box *b = &world->c->boxes[m->box_first + i];
        const int alongx = b->half.x > b->half.z;
        const float thin = alongx ? b->half.z : b->half.x, wide = alongx ? b->half.x : b->half.z;
        if (thin > 0.35f || wide < 0.9f || b->half.y < 0.9f || b->center.y - b->half.y > 0.6f) continue;
        for (int k = 0; k < 1 + (int)(wide / 2.5f) && n < DECOR_MAX; k++) {
            const u32 h = hash_u32(seed * 733 + (u32)i * 31 + (u32)k);
            if (h % 100 > 34) continue;
            const float along = ((float)(h >> 8 & 255) / 255 * 2 - 1) * (wide - 0.6f), out = (alongx ? b->center.z : b->center.x) < 0 ? -1 : 1;
            const vec3 local = alongx ? v3(b->center.x + along, b->center.y - b->half.y, b->center.z + out * thin) : v3(b->center.x + out * thin, b->center.y - b->half.y, b->center.z + along);
            const float yaw = p->yaw + (alongx ? (out > 0 ? 0 : PI_F) : out * PI_F / 2), scale = minf(b->half.y * 2 / 2.6f, 1.4f) * (0.65f + 0.35f * (float)(h >> 24) / 255);
            const vec3 pos = v3_add(p->pos, yaw_rotate(v3_mul(local, p->scale), p->yaw));
            const vis c = vis_create_content(ivy_model, pos, yaw, scale, plant_tint(h));
            if (c.count) { v[n] = c; at[n++] = (spot){ pos.x, pos.z }; }
        }
    }
    return n;
}

static void decor_set(int set, int cell, int on) {
    decor_cell *d = &decor_cells[set][cell];
    d->loaded = (u8)on;
    if (!on) {
        for (int i = 0; i < d->count; i++) { decor_used -= d->v[i].count; vis_free(&d->v[i]); }
        free(d->v); free(d->at);
        d->v = 0; d->at = 0; d->count = 0;
        return;
    }
    static decor list[DECOR_MAX];
    static vis v[DECOR_MAX]; static spot at[DECOR_MAX];
    const float x0 = (float)(cell % CELLS) * CELL_SIZE - WORLD_HALF, z0 = (float)(cell / CELLS) * CELL_SIZE - WORLD_HALF;
    const int found = world_decor(world->ground, x0, z0, CELL_SIZE, set, list, DECOR_MAX);
    int n = 0;
    for (int i = 0; i < found; i++) {
        const decor *k = &list[i];
        u32 hit;
        const float r = set ? 0.35f : 0.9f;
        if (phys_sphere(world->phys, v3_add(k->pos, v3(0, r + 0.1f, 0)), r, BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE) | BODY_BIT(BODY_LOOT), &hit, 1)) continue;
        const u32 h = hash_u32((u32)cell * 977 + (u32)i);
        const int model = decor_model[k->kind];
        if (model < 0 || g_assets.model_of[model] == NONE16) continue;
        const quat lean = set ? quat_mul(quat_axis(v3_norm(v3(k->up.z, 0, -k->up.x + 1e-5f)), acosf(minf(k->up.y, 1))), quat_yaw(k->yaw)) : quat_yaw(k->yaw);
        const vis c = vis_create(g_assets.model_of[model], k->pos, lean, k->scale, plant_tint(h));
        if (c.count) { v[n] = c; at[n++] = (spot){ k->pos.x, k->pos.z }; }
    }
    if (!set) for (int ring = 0; ring < RINGS; ring++) {
        const u32 *f = cell_first[STATIC_PROP][ring];
        for (u32 i = f[cell]; i < f[cell + 1]; i++) n = ivy(&world->layout->props[cell_items[STATIC_PROP][ring][i]], cell_items[STATIC_PROP][ring][i], v, at, n);
    }
    d->v = malloc(((size_t)n + 1) * sizeof *v);
    d->at = malloc(((size_t)n + 1) * sizeof *at);
    if (!d->v || !d->at) die("out of memory");
    memcpy(d->v, v, (size_t)n * sizeof *v);
    memcpy(d->at, at, (size_t)n * sizeof *at);
    d->count = (u16)n;
    for (int i = 0; i < n; i++) decor_used += v[i].count;
}

void stream_clear(vec3 pos, float radius) {
    if (!world) return;
    for (int set = 0; set < DECOR_SETS; set++) for (int k = 0; k < 4; k++) {
        decor_cell *d = &decor_cells[set][cell_of(v3(pos.x + (k & 1 ? radius : -radius), 0, pos.z + (k & 2 ? radius : -radius)))];
        for (int i = 0; i < d->count; i++) {
            const float dx = d->at[i].x - pos.x, dz = d->at[i].z - pos.z;
            if (dx * dx + dz * dz < radius * radius) { decor_used -= d->v[i].count; vis_free(&d->v[i]); }
        }
    }
}

void stream_update(const sim *s, vec3 eye, float distance, int everything) {
    if (world != s) return;
    int budget = everything ? 1 << 30 : 24;
    /* What is left behind goes first, or a long journey would need room for both ends */
    for (int on = 0; on < 2; on++) for (int k = 0; k < RINGS + DECOR_SETS; k++) {
        const int set = k < RINGS ? -1 : RINGS + DECOR_SETS - 1 - k;                 /* small things first */
        const float reach = set < 0 ? k == RING_WOOD ? minf(distance, WOOD_REACH) : distance * ring_reach[k] : set ? distance * 0.13f : minf(distance, WOOD_REACH);
        for (int cell = 0; cell < CELL_COUNT; cell++) {
            const float x0 = (float)(cell % CELLS) * CELL_SIZE - WORLD_HALF, z0 = (float)(cell / CELLS) * CELL_SIZE - WORLD_HALF;
            const float dx = maxf(maxf(x0 - eye.x, eye.x - x0 - CELL_SIZE), 0), dz = maxf(maxf(z0 - eye.z, eye.z - z0 - CELL_SIZE), 0);
            const float d2 = dx * dx + dz * dz;
            const int is = set < 0 ? loaded[k][cell] : decor_cells[set][cell].loaded;
            /* Some slack, or walking along a border would load and drop the same cells */
            const int want = d2 < reach * reach || (is && d2 < (reach + 32) * (reach + 32));
            if (want == is || want != on) continue;
            if (set == 0 && on && decor_used > DECOR_SLOTS) break;
            if (budget-- <= 0) return;
            if (set < 0) cell_set(k, cell, want); else decor_set(set, cell, want);
        }
    }
}

void stream_node_changed(u32 node) {
    if (!world || !loaded[node_ring[node]][cell_of(world->layout->nodes[node].pos)]) return;
    if (node_ring[node] == RING_WOOD) decor_used -= node_vis[node].count;
    vis_free(&node_vis[node]);
    node_vis[node] = node_create(node);
    if (node_ring[node] == RING_WOOD) decor_used += node_vis[node].count;
}
void stream_node_down(u32 node, int down) { node_down[node] = down != 0; stream_node_changed(node); }
