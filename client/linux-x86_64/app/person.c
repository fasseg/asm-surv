/* People: how they go, what they do on top of it, their faces, and their feet on uneven ground. */
#include "app/app.h"
#include "app/visual.h"

enum { GO_IDLE, GO_WALK, GO_RUN, GO_SPRINT, GO_WALK_BACK, GO_RUN_BACK, GO_LEFT, GO_RIGHT, GO_LOW_IDLE, GO_LOW_WALK, GO_LOW_BACK,
       GO_TURN_LEFT, GO_TURN_RIGHT, GO_IDLE_2, GO_IDLE_3, GO_COUNT };
static const char *const go_names[GO_COUNT] = { "idle", "walk", "run", "sprint", "walk_back", "run_back", "walk_left", "walk_right", "crouch_idle", "crouch_walk", "crouch_back",
                                                "turn_left", "turn_right", "idle_2", "idle_3" };
enum { HIPS, SPINE, SPINE_B, CHEST, NECK, HEAD, JAW, EYE_L, EYE_R, LID_L, LID_R, BROW_L, BROW_R, ARM_L, ARM_R,
       THIGH_L, SHIN_L, FOOT_L, TOE_L, THIGH_R, SHIN_R, FOOT_R, TOE_R, BONE_PARTS };
static const char *const part_names[BONE_PARTS] = { "hips", "spine", "spine_b", "chest", "neck", "head", "jaw", "eye_l", "eye_r", "lid_l", "lid_r", "brow_l", "brow_r",
                                                    "upper_arm_l", "upper_arm_r", "upper_leg_l", "lower_leg_l", "foot_l", "toe_l", "upper_leg_r", "lower_leg_r", "foot_r", "toe_r" };

/* What a skeleton has of all this. upper: how much of each bone goes with what the arms do */
typedef struct kind { int known; const pak_clip *go[GO_COUNT]; int part[BONE_PARTS]; float upper[MAX_BONES_PER_RIG]; u8 arm[MAX_BONES_PER_RIG]; /* 1 in the left arm, 2 in the right */ } kind;
static kind kinds[MAX_SKELETONS];

static kind *kind_of(int skeleton) {
    static const pak_clip *loaded;
    if (loaded != g_assets.clips) { memset(kinds, 0, sizeof kinds); loaded = g_assets.clips; }
    if (skeleton < 0 || skeleton >= MAX_SKELETONS) return 0;
    kind *k = &kinds[skeleton];
    if (!k->known) {
        k->known = -1;
        for (int i = 0; i < BONE_PARTS; i++) k->part[i] = skeleton_bone(skeleton, part_names[i]);
        for (int i = 0; i < GO_COUNT; i++) k->go[i] = skeleton_clip(skeleton, go_names[i]);
        const int *b = k->part;
        if (b[HIPS] != 0 || b[SPINE] < 0 || b[SPINE_B] < 0 || b[CHEST] < 0 || b[THIGH_L] < 0 || b[THIGH_R] < 0 || b[SHIN_L] < 0 || b[SHIN_R] < 0 || b[FOOT_L] < 0 || b[FOOT_R] < 0
            || !k->go[GO_IDLE] || !k->go[GO_WALK] || !k->go[GO_RUN]) return 0;
        const pak_skeleton *s = &g_assets.skeletons[skeleton];
        for (u32 i = 0; i < s->bone_count; i++) {
            const int parent = g_assets.bones[s->first_bone + i].parent;
            k->upper[i] = (int)i == b[SPINE] ? 0.35f : (int)i == b[SPINE_B] ? 0.7f : parent >= 0 && k->upper[parent] > 0.5f ? 1 : 0;
            k->arm[i] = (int)i == b[ARM_L] ? 1 : (int)i == b[ARM_R] ? 2 : parent >= 0 ? k->arm[parent] : 0;
        }
        k->known = 1;
    }
    return k->known > 0 ? k : 0;
}

int rig_is_person(const rig *r) { return r->v.count && kind_of(g_assets.models[r->v.model].skeleton) != 0; }
const pak_clip *rig_clip(const rig *r, const char *name) { return r->v.count ? skeleton_clip(g_assets.models[r->v.model].skeleton, name) : 0; }

static float seconds(const pak_clip *c) { return maxf((float)c->frame_count / 30, 0.1f); }
static float made_for(const pak_clip *c, float otherwise) { return c->speed ? (float)c->speed * 0.001f : otherwise; }

/* --- going --- */
/* Two clips next to each other in speed, how far between them, and what a cycle of that takes and covers */
typedef struct gear { const pak_clip *a, *b; float t, period, stride; int reversed; } gear;

static gear gear_of(const kind *k, int back, float pace) {
    const pak_clip *slow = k->go[back ? GO_WALK_BACK : GO_WALK], *fast = k->go[back ? GO_RUN_BACK : GO_RUN], *top = back ? 0 : k->go[GO_SPRINT];
    gear x = { .reversed = back && (!slow || !fast) };          /* who has no steps back takes the others the other way round */
    if (!slow) slow = k->go[GO_WALK];
    if (!fast) fast = k->go[GO_RUN];
    const float v0 = made_for(slow, 1.6f), v1 = made_for(fast, 5), v2 = top ? made_for(top, 6.5f) : 0;
    if (pace > v1 && top && v2 > v1) { x.a = fast; x.b = top; x.t = clampf((pace - v1) / (v2 - v1), 0, 1); }
    else { x.a = slow; x.b = fast; x.t = v1 > v0 ? clampf((pace - v0) / (v1 - v0), 0, 1) : 0; }
    const float ta = seconds(x.a), tb = seconds(x.b);
    x.period = lerpf(ta, tb, x.t);
    x.stride = lerpf(made_for(x.a, 1.6f) * ta, made_for(x.b, 5) * tb, x.t);
    return x;
}

static void steps(const gear *x, int skeleton, float phase, bone_pose *out) {
    const int bones = (int)g_assets.skeletons[skeleton].bone_count;
    if (x->reversed) phase = 1 - phase;
    if (x->t < 0.999f) pose_sample(skeleton, x->a, phase * seconds(x->a), out);
    if (x->t > 0.001f) {
        bone_pose other[MAX_BONES_PER_RIG];
        pose_sample(skeleton, x->b, phase * seconds(x->b), x->t < 0.999f ? other : out);
        if (x->t < 0.999f) pose_blend(out, other, bones, x->t);
    }
}

typedef struct pace { float speed, moving, turning; } pace;

static pace pace_of(const rig *r, const kind *k) {
    const rig_person *p = &r->person;
    pace v = { .speed = sqrtf(p->fwd * p->fwd + p->right * p->right) };
    v.moving = smoothf(0.05f, 0.9f, v.speed);
    v.turning = k->go[GO_TURN_LEFT] && k->go[GO_TURN_RIGHT] ? (1 - v.moving) * smoothf(0.5f, 1.6f, fabsf(r->motion.spin)) : 0;
    return v;
}

/* Cycles a second so that the ground passes as fast as the feet go back */
static float rate_of(const rig *r, const kind *k, pace v) {
    const rig_person *p = &r->person;
    const float low = k->go[GO_LOW_WALK] ? r->motion.crouch : 0, shorter = maxf(v.moving, 0.35f);
    const gear x = gear_of(k, p->backing, v.speed);
    float rate = minf(v.speed / maxf(x.stride * shorter, 0.01f), 1.7f / x.period);
    if (low > 0) {
        const float t = seconds(k->go[GO_LOW_WALK]);
        rate = lerpf(rate, minf(v.speed / maxf(made_for(k->go[GO_LOW_WALK], 2) * t * shorter, 0.01f), 1.7f / t), low);
    }
    if (p->side > 0) {
        const float t = seconds(k->go[GO_LEFT]);
        rate = lerpf(rate, clampf(v.speed / (made_for(k->go[GO_LEFT], 1) * t), 0.6f / t, 1.7f / t), p->side);
    }
    if (v.turning > 0) {
        const pak_clip *c = k->go[GO_TURN_LEFT];
        rate = lerpf(rate, clampf(fabsf(r->motion.spin) / made_for(c, 2), 0.5f, 1.8f) / seconds(c), v.turning);
    }
    return rate;
}

/* The blend of standing, walking, running, their ways back and sideways, and the same crouched */
static void going(const rig *r, const kind *k, int skeleton, pace v, bone_pose *local) {
    const rig_person *p = &r->person;
    const int bones = (int)g_assets.skeletons[skeleton].bone_count, far = p->far;
    const float low = k->go[GO_LOW_WALK] && k->go[GO_LOW_IDLE] ? (far ? roundf(r->motion.crouch) : r->motion.crouch) : 0;
    const float back = far ? (float)p->backing : smoothf(0, 1, p->back), moving = far ? roundf(v.moving) : v.moving;
    bone_pose other[MAX_BONES_PER_RIG], third[MAX_BONES_PER_RIG];
    if (low < 0.999f) {
        if (moving > 0.001f) {
            if (back < 0.999f) { const gear x = gear_of(k, 0, v.speed); steps(&x, skeleton, r->phase, local); }
            if (back > 0.001f) {
                const gear x = gear_of(k, 1, v.speed);
                steps(&x, skeleton, r->phase, back < 0.999f ? other : local);
                if (back < 0.999f) pose_blend(local, other, bones, back);
            }
            if (p->side > 0.01f && !far) {
                const pak_clip *c = k->go[p->right > 0 ? GO_RIGHT : GO_LEFT];
                pose_sample(skeleton, c, r->phase * seconds(c), other);
                pose_blend(local, other, bones, p->side);
            }
        }
        if (moving < 0.999f) {
            bone_pose *idle = moving > 0.001f ? other : local;
            pose_sample(skeleton, k->go[GO_IDLE], p->idle_time, idle);
            if (v.turning > 0.01f && !far) {                    /* steps on the spot */
                const pak_clip *c = k->go[r->motion.spin > 0 ? GO_TURN_LEFT : GO_TURN_RIGHT];
                pose_sample(skeleton, c, r->phase * seconds(c), third);
                pose_blend(idle, third, bones, v.turning);
            }
            if (idle != local) pose_blend(local, other, bones, 1 - moving);
        }
    }
    if (low > 0.001f) {
        bone_pose *down = low < 0.999f ? third : local;
        const pak_clip *c = k->go[p->backing && k->go[GO_LOW_BACK] ? GO_LOW_BACK : GO_LOW_WALK];
        if (moving > 0.001f) pose_sample(skeleton, c, r->phase * seconds(c), down);
        if (moving < 0.999f) {
            pose_sample(skeleton, k->go[GO_LOW_IDLE], p->idle_time, moving > 0.001f ? other : down);
            if (moving > 0.001f) pose_blend(down, other, bones, 1 - moving);
        }
        if (down != local) pose_blend(local, third, bones, low);
    }
}

/* --- on top of going --- */
static void ask(rig_part part[2], float *fade, rig_part now, float dt, float seconds_, int begun) {
    if (now.clip != part[0].clip || now.keep != part[0].keep) { part[1] = part[0]; *fade = begun && !now.cut ? 0 : 1; }
    part[0] = now;
    part[1].time += dt;
    *fade = minf(1, *fade + dt / seconds_);
}

/* What a creature does by number, as a person does it */
static void creature_asks(rig *r, int skeleton, int clip) {
    rig_person *p = &r->person;
    static const char *const deaths[] = { "die", "die_2", "die_3", "knockback" };
    const pak_clip *c = 0;
    if (clip == CLIP_DIE && !(c = skeleton_clip(skeleton, deaths[p->who & 3]))) c = skeleton_clip(skeleton, "die");
    p->whole = (rig_part){ c, r->time };
    c = 0;
    /* Every other one of those that can claws with both hands */
    if (clip == CLIP_ATTACK && (!(p->who & 1) || !(c = skeleton_clip(skeleton, "scratch")))) c = skeleton_clip(skeleton, "attack");
    if (clip == CLIP_HIT) c = skeleton_clip(skeleton, "hit");
    /* Between two blows it stays squared up to its prey, on its own clock: a gun stays up as its shot left it */
    const int tense = !c && clip != CLIP_DIE && r->motion.fight > 0.5f;
    float time = r->time;
    if (tense && (c = skeleton_clip(skeleton, "fight"))) time = p->idle_time;
    else if (tense && r->motion.armed && (c = skeleton_clip(skeleton, "attack"))) time = seconds(c);
    /* No shot leaves a lowered gun: the first one may come before it is up */
    p->upper = (rig_part){ c, time, .cut = clip == CLIP_ATTACK && r->motion.armed };
    p->legs = 1;
    p->shut = clip == CLIP_DIE;
    p->brows = clip == CLIP_HIT ? 8 : 0;
    p->talk = clip == CLIP_ATTACK ? 0.8f : 0;                  /* they bite at what they hit */
    p->eye_yaw = r->motion.look_yaw * 0.5f; p->eye_pitch = r->motion.look_pitch * 0.5f;
}

void person_near(rig *r, int clip, vec3 pos) {
    const float dist = v3_dist(pos, g.eye);
    r->person.far = dist > 40;
    r->person.feet = dist < 25 && clip != CLIP_DIE;
}

static void turn(bone_pose *b, quat q) { b->rot = quat_mul(b->rot, q); }
static quat about_x(float degrees) { return quat_axis(v3(1, 0, 0), degrees * (PI_F / 180)); }

/* Lids, eyes, brows and the jaw, in their own bones' space */
static void face(const rig *r, const kind *k, bone_pose *local) {
    const rig_person *p = &r->person;
    const int *b = k->part;
    const float blink = p->blink < 0 ? sinf(clampf(-p->blink / 0.16f, 0, 1) * PI_F) : 0, shut = maxf(p->shut, blink);
    const float lids = (p->wide ? -35 : -28) * shut;           /* her eyes are higher: at 28 a slit of white stays */
    if (b[LID_L] >= 0 && b[LID_R] >= 0 && shut > 0.01f) { turn(&local[b[LID_L]], about_x(lids)); turn(&local[b[LID_R]], about_x(lids)); }
    if (b[JAW] >= 0 && p->talk > 0.01f) {
        const float t = g.time + (float)(p->who % 16);
        turn(&local[b[JAW]], about_x(-p->talk * (3 + 13 * fabsf(sinf(t * 9.5f)) * (0.55f + 0.45f * sinf(t * 2.3f)))));
    }
    if (b[BROW_L] >= 0 && b[BROW_R] >= 0 && p->brows != 0) { turn(&local[b[BROW_L]], about_x(p->brows)); turn(&local[b[BROW_R]], about_x(p->brows)); }
    if (b[EYE_L] >= 0 && b[EYE_R] >= 0 && (p->eye_yaw != 0 || p->eye_pitch != 0)) {
        const quat q = quat_mul(quat_yaw(clampf(p->eye_yaw, -0.5f, 0.5f)), quat_axis(v3(1, 0, 0), clampf(p->eye_pitch, -0.35f, 0.35f)));
        turn(&local[b[EYE_L]], q); turn(&local[b[EYE_R]], q);
    }
}

static quat euler(float pitch, float yaw, float roll) {
    return quat_mul(quat_yaw(yaw), quat_mul(quat_axis(v3(1, 0, 0), pitch), quat_axis(v3(0, 0, 1), roll)));
}

/* The hips towards where the legs go and the chest back to where it looks, bending, aiming, flinching, looking */
static void turns_of(const rig *r, const kind *k, int bones, float heading, quat *turns) {
    const rig_motion *m = &r->motion;
    const int *b = k->part;
    for (int i = 0; i < bones; i++) turns[i] = (quat){ 0, 0, 0, 1 };
    const float pitch = m->flinch.x + m->aim, yaw = m->bend + m->flinch.y, roll = m->flinch.z;
    turns[b[HIPS]] = quat_yaw(heading);
    turns[b[SPINE]] = quat_yaw(-heading * 0.45f);
    turns[b[SPINE_B]] = quat_mul(euler(pitch * 0.4f, yaw * 0.4f, roll * 0.4f), quat_yaw(-heading * 0.35f));
    turns[b[CHEST]] = quat_mul(euler(pitch * 0.6f, yaw * 0.6f, roll * 0.6f), quat_yaw(-heading * 0.2f));
    if (m->arms != 0 && b[ARM_L] >= 0 && b[ARM_R] >= 0) turns[b[ARM_L]] = turns[b[ARM_R]] = euler(m->arms, 0, 0);
    /* What the chest adds, the head takes back */
    if (b[NECK] >= 0) turns[b[NECK]] = euler((m->look_pitch - m->flinch.x) * 0.45f, (m->look_yaw - m->bend) * 0.45f, 0);
    if (b[HEAD] >= 0) turns[b[HEAD]] = euler(m->look_pitch * 0.55f, (m->look_yaw - m->bend) * 0.55f, 0);
}

int person_step(rig *r, int skeleton, int clip, float time, float dt, int pose) {
    const kind *k = kind_of(skeleton);
    rig_person *p = &r->person;
    rig_motion *m = &r->motion;
    if (clip != r->clip) { r->clip = clip; r->time = 0; }
    r->time = time >= 0 ? time : r->time + dt;
    r->fade = 1;
    if (clip >= 0) creature_asks(r, skeleton, clip);

    /* Where the legs go: ahead with the hips turned up to a right angle, backwards beyond that, slowly sideways in steps of their own */
    const float ease = 1 - expf(-dt * 9), slow = 1 - expf(-dt * 7);
    p->fwd = lerpf(p->fwd, m->fwd, ease); p->right = lerpf(p->right, m->right, ease);
    const pace v = pace_of(r, k);
    const float way = atan2f(p->right, p->fwd), off = fabsf(way);
    if (v.speed < 0.15f) p->backing = 0;
    else if (off > 2.0f) p->backing = 1;
    else if (off < 1.65f) p->backing = 0;
    p->back = lerpf(p->back, p->backing, 1 - expf(-dt * 10));
    const float sides = k->go[GO_LEFT] && k->go[GO_RIGHT] ? smoothf(0.9f, 1.25f, off) * smoothf(2.3f, 1.95f, off) * smoothf(2.4f, 1.5f, v.speed) * smoothf(0.2f, 0.5f, v.speed) * (1 - m->crouch) : 0;
    p->side = lerpf(p->side, sides, slow);
    const float hips = clampf(p->backing ? remainderf(way + PI_F, 2 * PI_F) : way, -1.45f, 1.45f) * smoothf(0.2f, 0.8f, v.speed) * (1 - p->side);
    p->heading = lerpf(p->heading, -hips, slow);
    r->phase += rate_of(r, k, v) * dt;
    r->phase -= floorf(r->phase);
    p->idle_time += dt;
    p->blink -= dt;
    if (p->blink < -0.16f) p->blink = 2.2f + (float)(hash_u32(p->who * 31 + ++p->blinks) % 1000) * 0.004f;

    /* Now and then somebody who stands around does something else, the same one on every screen */
    rig_part whole = p->whole;
    if (!whole.clip && !p->upper.clip && v.speed < 0.05f && m->crouch < 0.01f && g.s && !p->far) {
        const float clock = (float)(g.s->tick % 1048576) * SIM_DT + (float)(p->who % 16), span = floorf(clock / 12);
        const pak_clip *c = k->go[GO_IDLE_2 + (p->holds ? 0 : hash_u32((u32)span + p->who * 7) & 1)];      /* looks around, or rubs the neck with a free hand */
        if (c && hash_u32((u32)span * 3 + p->who) % 2 == 0 && clock - span * 12 < seconds(c)) whole = (rig_part){ c, clock - span * 12 };
    }
    if (p->upper.clip != p->uppers[0].clip || p->upper.keep != p->uppers[0].keep) { p->legs_of[1] = p->legs_of[0]; }
    ask(p->wholes, &p->whole_fade, whole, dt, 0.24f, p->begun);
    ask(p->uppers, &p->upper_fade, p->upper, dt, 0.16f, p->begun);
    p->legs_of[0] = p->legs;
    p->begun = 1;
    if (!pose) return 0;

    const int bones = (int)g_assets.skeletons[skeleton].bone_count;
    bone_pose local[MAX_BONES_PER_RIG], other[MAX_BONES_PER_RIG], gone[MAX_BONES_PER_RIG];
    const float f = smoothf(0, 1, p->whole_fade);
    const float legs = (p->wholes[0].clip ? 0 : f) + (p->wholes[1].clip || f >= 1 ? 0 : 1 - f);   /* how much of it is going */
    if (!p->wholes[0].clip || (!p->wholes[1].clip && f < 1)) going(r, k, skeleton, v, gone);
    if (p->wholes[0].clip) pose_sample(skeleton, p->wholes[0].clip, p->wholes[0].time, local);
    else memcpy(local, gone, sizeof(bone_pose) * (size_t)bones);
    if (f < 1 && (p->wholes[0].clip || p->wholes[1].clip)) {
        if (p->wholes[1].clip) { pose_sample(skeleton, p->wholes[1].clip, p->wholes[1].time, other); pose_blend(local, other, bones, 1 - f); }
        else pose_blend(local, gone, bones, 1 - f);
    }
    const float up = smoothf(0, 1, p->upper_fade);
    for (int i = 1; i >= 0; i--) {
        const float w = i ? 1 - up : up, below = p->legs_of[i] * (1 - v.moving) * legs;
        if (!p->uppers[i].clip || w < 0.001f) continue;
        pose_sample(skeleton, p->uppers[i].clip, p->uppers[i].time, other);
        for (int b = 0; b < bones; b++) {
            float share = p->uppers[i].keep & k->arm[b] ? 0 : w * lerpf(k->upper[b], 1, below);
            /* What fades out makes way for what fades in, not for how he goes: the arms do not drop between two clips */
            if (i && p->uppers[0].clip && !(p->uppers[0].keep & k->arm[b])) share /= 1 - up * lerpf(k->upper[b], 1, p->legs_of[0] * (1 - v.moving) * legs);
            if (share > 0.001f) pose_blend(&local[b], &other[b], 1, share);
        }
    }
    if (!p->far) face(r, k, local);
    quat turns[MAX_BONES_PER_RIG];
    turns_of(r, k, bones, p->heading * legs, turns);
    pose_global(skeleton, local, turns, r->global);
    return 1;
}

/* --- feet on the ground --- */
static float ground_under(vec3 at, float base) {
    ray_hit hit;
    const u32 kinds_ = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE);
    if (!phys_raycast(g.s->phys, v3(at.x, base + 0.7f, at.z), v3(0, -1, 0), 1.4f, kinds_, PHYS_NONE, &hit)) return 0;
    return hit.pos.y - base;
}

static quat arc(vec3 a, vec3 b) {
    const vec3 c = v3_cross(a, b);
    quat q = { c.x, c.y, c.z, 1 + v3_dot(a, b) };
    const float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-5f) return (quat){ 0, 0, 0, 1 };
    return (quat){ q.x / l, q.y / l, q.z / l, q.w / l };
}

/* Bends the knee and swings the leg so that the ankle gets to `goal`, the foot tipped along the slope. All of it turns
   what the clip gave, so nothing twists. */
static void leg(bone_pose *b, int thigh, int shin, int foot, int toe, vec3 goal, float tip) {
    const vec3 hip = b[thigh].pos, knee = b[shin].pos, ankle = b[foot].pos;
    const vec3 upper = v3_sub(knee, hip), lower = v3_sub(ankle, knee);
    const float l1 = v3_len(upper), l2 = v3_len(lower);
    if (l1 < 0.01f || l2 < 0.01f) return;
    const float reach = clampf(v3_dist(hip, goal), fabsf(l1 - l2) + 0.05f, l1 + l2 - 0.004f);
    const float now = acosf(clampf(-v3_dot(upper, lower) / (l1 * l2), -1, 1)), want = acosf(clampf((l1 * l1 + l2 * l2 - reach * reach) / (2 * l1 * l2), -1, 1));
    vec3 axis = v3_cross(upper, lower);
    axis = v3_len(axis) > 1e-4f ? v3_norm(axis) : v3(1, 0, 0);
    const quat bend = quat_axis(axis, now - want);
    const vec3 bent = v3_add(knee, quat_rotate(bend, lower));
    const quat swing = arc(v3_norm(v3_sub(bent, hip)), v3_norm(v3_sub(goal, hip)));
    b[thigh].rot = quat_mul(swing, b[thigh].rot);
    b[shin].pos = v3_add(hip, quat_rotate(swing, upper));
    b[shin].rot = quat_mul(swing, quat_mul(bend, b[shin].rot));
    const vec3 end = v3_add(hip, quat_rotate(swing, v3_sub(bent, hip)));
    vec3 ahead = toe >= 0 ? v3_sub(b[toe].pos, ankle) : v3(0, 0, -1);
    const float height = ahead.y;
    ahead.y = 0;
    /* Only a foot that stands is laid along the slope */
    const float flat = toe >= 0 ? smoothf(0.09f, 0.03f, fabsf(height + 0.06f)) : 0;
    const quat tilt = v3_len(ahead) > 0.01f ? quat_axis(v3_norm(v3_cross(ahead, v3(0, 1, 0))), tip * flat) : (quat){ 0, 0, 0, 1 };
    if (toe >= 0) { b[toe].pos = v3_add(end, quat_rotate(tilt, v3_sub(b[toe].pos, ankle))); b[toe].rot = quat_mul(tilt, b[toe].rot); }
    b[foot].pos = end;
    b[foot].rot = quat_mul(tilt, b[foot].rot);
}

void rig_ground(rig *r, vec3 pos, quat rot, float scale, float dt) {
    if (!r->v.count) return;
    const kind *k = kind_of(g_assets.models[r->v.model].skeleton);
    if (!k) return;
    rig_person *p = &r->person;
    const int *b = k->part, on = p->feet && !p->far && g.s && scale > 0;
    const float ease = 1 - expf(-dt * 14), still = sqrtf(p->fwd * p->fwd + p->right * p->right) < 0.1f;
    for (int i = 0; i < 2; i++) {
        float want = 0, tip = 0;
        if (on) {
            const int toe = b[i ? TOE_R : TOE_L];
            const vec3 ankle = v3_add(pos, v3_mul(quat_rotate(rot, r->global[b[i ? FOOT_R : FOOT_L]].pos), scale));
            const float under = ground_under(ankle, pos.y);
            want = clampf(under, -0.45f, 0.4f) / scale;
            if (toe >= 0) {
                const vec3 toes = v3_add(pos, v3_mul(quat_rotate(rot, r->global[toe].pos), scale));
                const float along = sqrtf((toes.x - ankle.x) * (toes.x - ankle.x) + (toes.z - ankle.z) * (toes.z - ankle.z));
                if (along > 0.03f) tip = clampf(atan2f(ground_under(toes, pos.y) - under, along), -0.6f, 0.6f);
            }
        }
        /* Who stands still does not follow every grain */
        if (!p->grounded && on) { p->ground[i] = want; p->tip[i] = tip; }
        else if (!on || !still || fabsf(want - p->ground[i]) > 0.012f) p->ground[i] = lerpf(p->ground[i], want, ease);
        if (!on || !still || fabsf(tip - p->tip[i]) > 0.03f) p->tip[i] = lerpf(p->tip[i], tip, ease);
    }
    p->grounded = (u8)on;
    if (fabsf(p->ground[0]) + fabsf(p->ground[1]) + fabsf(p->tip[0]) + fabsf(p->tip[1]) < 0.004f) return;
    /* The body is never lifted: the hips come down to the lower foot, the knee of the other bends */
    const float lower = minf(0, minf(p->ground[0], p->ground[1]));
    const vec3 goal[2] = { v3_add(r->global[b[FOOT_L]].pos, v3(0, p->ground[0], 0)), v3_add(r->global[b[FOOT_R]].pos, v3(0, p->ground[1], 0)) };
    const int bones = (int)g_assets.skeletons[g_assets.models[r->v.model].skeleton].bone_count;
    for (int i = 0; i < bones; i++) r->global[i].pos.y += lower;
    leg(r->global, b[THIGH_L], b[SHIN_L], b[FOOT_L], b[TOE_L], goal[0], p->tip[0]);
    leg(r->global, b[THIGH_R], b[SHIN_R], b[FOOT_R], b[TOE_R], goal[1], p->tip[1]);
}
