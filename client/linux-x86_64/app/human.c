#include "app/human.h"
#include <stdio.h>

/* The speeds of the survivor's clips, see chars.rs */
#define WALK_SPEED 1.6f
#define RUN_SPEED 5.0f

vec3 worn_middle(const vis *v, float up) {
    if (!v->count) return v3(0, 0, 0);
    const pak_model *m = &g_assets.models[v->model];
    return v3((m->bounds_min[0] + m->bounds_max[0]) * 0.5f, lerpf(m->bounds_min[1], m->bounds_max[1], up), (m->bounds_min[2] + m->bounds_max[2]) * 0.5f);
}

int human_due(const human *h, float dist, u32 who, u32 frame) {
    if (!h->shown) return 1;
    const u32 every = eng_seen(h->body.v.base, h->body.v.count) ? (dist < 20 ? 1 : dist < 45 ? 2 : dist < 90 ? 3 : 4)
                                                                 : dist < 12 ? 2 : dist < 80 ? 8 : 16;   /* his shadow may still show */
    return (frame + who) % every == 0;
}

void human_free(human *h) {
    if (!h->shown) return;
    rig_free(&h->body); rig_free(&h->hair); rig_free(&h->jeans); rig_free(&h->held);
    for (int i = 0; i < WEAR_COUNT; i++) rig_free(&h->worn[i]);
    h->shown = 0;
}

/* --- looks. The models are light grey where these go, a tint can only darken. Linear 0xBBGGRR --- */
static const u32 hair_tints[LOOK_HAIR_TINTS] = { 0x060708, 0x090e17, 0x122038, 0x4585bf, 0x0d216b, 0x55595c };       /* black, dark brown, brown, blond, red, grey */
static const u32 eye_tints[LOOK_EYES] = { 0x0f214d, 0xbf8059, 0x408059, 0x9e9e99 };                                  /* brown, blue, green, grey */
static const u32 shirt_tints[LOOK_SHIRTS] = { 0x2b1f1a, 0x475459, 0x12174d, 0x17291f, 0x2e5473, 0x171717, 0x38331a, 0x1a263d };
static const u32 skin_tints[2][LOOK_SKINS] = { { 0xffffff, 0x8f9694, 0x292f3b }, { 0xfff2d9, 0xbfcfc4, 0x1f2430 } };  /* of the arms, against the light man's */
enum { PART_SHIRT, PART_IRIS, PART_FACE_HAIR };             /* the first parts of char_man_* and char_woman_*, see FORMAT.md */

u32 look_skin_tint(look_parts l) { return TINT_INDOOR & skin_tints[l.woman][l.skin]; }
u32 look_shirt_tint(look_parts l) { return shirt_tints[l.shirt]; }

/* Whether this is worn there, in his size or in hers */
static int wears(const human *h, int slot, const char *model) {
    if (!h->worn[slot].v.count) return 0;
    const char *name = g_assets.models[h->worn[slot].v.model].name;
    const size_t n = strlen(model);
    return !strncmp(name, model, n) && (!name[n] || !strcmp(name + n, "_w"));
}

/* The model of an item for this body */
static int worn_model(const content *c, u16 item, int woman) {
    const u16 id = c->items[item].model;
    if (id >= c->model_count || g_assets.model_of[id] == NONE16) return -1;
    char name[48];
    snprintf(name, sizeof name, "%s_w", c->models[id].id);
    const int hers = woman ? assets_model(name) : -1;
    return hers >= 0 ? hers : g_assets.model_of[id];
}

static void embody(human *h, u32 look) {
    const look_parts l = look_of(look);
    char name[40];
    /* The gait goes on where the old body was */
    const rig old = h->body;
    rig_free(&h->body); rig_free(&h->jeans);
    for (int i = 0; i < WEAR_COUNT; i++) { rig_free(&h->worn[i]); h->worn_item[i] = NONE16; }
    snprintf(name, sizeof name, "char_%s_%d_%d", l.woman ? "woman" : "man", l.face, l.skin);
    const int model = assets_model(name);
    rig_create(&h->body, model < 0 ? assets_model("char_survivor") : model, TINT_DEFAULT);
    h->body.motion = old.motion; h->body.phase = old.phase;
    if (model >= 0) {
        vis_tint_part(&h->body.v, PART_SHIRT, 0x80000000u | shirt_tints[l.shirt]);
        vis_tint_part(&h->body.v, PART_IRIS, 0x80000000u | eye_tints[l.eyes]);
        vis_tint_part(&h->body.v, PART_FACE_HAIR, 0x80000000u | hair_tints[l.hair_tint]);
    }
    h->look = look; h->cover = -1; h->fresh = 1;
}

static void dress(human *h, const content *c, const human_state *st) {
    if (h->held_item != st->held) {
        rig_free(&h->held);
        h->held_item = st->held;
        h->fresh = 1;
        h->thing = (thing){ .style = HOLD_NOTHING };
        h->draw = h->pulled = h->full = h->fetch = h->whirl = h->spin = 0; h->fired = 10; h->cocked = !st->empty;
        const int model = st->held == NONE16 || c->items[st->held].model >= MAX_MODELS ? NONE16 : g_assets.model_of[c->items[st->held].model];
        if (model != NONE16) { rig_create(&h->held, model, TINT_DEFAULT); h->thing = held_find(model, &h->inside, &h->size); }
        /* From outside a pistol is aimed with the other hand around the first */
        if (h->thing.style == HOLD_PISTOL && !h->thing.left) { h->thing.left = "grip_thick"; h->thing.left_at = v3(-0.012f, -0.02f, -0.012f); }
    }
    if (h->look != st->look || !h->body.v.count) embody(h, st->look);
    const look_parts l = look_of(h->look);
    for (int i = 0; i < WEAR_COUNT; i++) {
        const u16 w = st->worn[i];
        if (w == h->worn_item[i]) continue;
        rig_free(&h->worn[i]);
        h->worn_item[i] = w;
        const int model = w == NONE16 ? -1 : worn_model(c, w, l.woman);
        if (model >= 0) rig_create(&h->worn[i], model, TINT_DEFAULT);
        h->fresh = 1;                                           /* new clothes have no pose yet */
    }
    /* Under a hood or a helmet the hair lies flat, in a closed one nobody sees it */
    enum { HAIR_FULL, HAIR_FLAT, HAIR_NONE };
    const int cover = wears(h, WEAR_HEAD, "wear_helmet_sealed") ? HAIR_NONE
                    : wears(h, WEAR_HEAD, "wear_hood") || wears(h, WEAR_HEAD, "wear_helmet_scrap") || wears(h, WEAR_HEAD, "wear_helmet_combat") ? HAIR_FLAT : HAIR_FULL;
    if (cover != h->cover) {
        char name[40];
        rig_free(&h->hair);
        h->cover = cover;
        if (cover == HAIR_FLAT) snprintf(name, sizeof name, "hair_%s_cap", l.woman ? "woman" : "man");
        else snprintf(name, sizeof name, "hair_%s_%d", l.woman ? "woman" : "man", l.hair);
        const int model = cover == HAIR_NONE ? -1 : assets_model(name);
        if (model >= 0) { rig_create(&h->hair, model, 0x80000000u | hair_tints[l.hair_tint]); h->fresh = 1; }
    }
    /* What is covered would only come through where the cloth folds */
    const int bare = !wears(h, WEAR_LEGS, "wear_trousers") && !wears(h, WEAR_TORSO, "wear_hazmat") && !wears(h, WEAR_TORSO, "wear_exosuit");
    if (!bare) rig_free(&h->jeans);
    else if (!h->jeans.v.count) { rig_create(&h->jeans, assets_model(l.woman ? "wear_jeans_w" : "wear_jeans"), TINT_DEFAULT); h->fresh = 1; }
}

/* --- arms --- */
enum { UPPER, LOWER, TWIST, HAND, GRIP, ARM_BONES };
static struct { int skeleton, arm[2][ARM_BONES], leg[2], hips; vec3 rest[2][ARM_BONES]; } bones = { .skeleton = -1 };

static void find_bones(int skeleton) {
    /* Men and women take turns in a crowd */
    static typeof(bones) known[MAX_SKELETONS];
    static u8 is_known[MAX_SKELETONS];
    if (bones.skeleton == skeleton) return;
    if (skeleton < MAX_SKELETONS && is_known[skeleton]) { bones = known[skeleton]; return; }
    static const char *const names[ARM_BONES] = { "upper_arm", "lower_arm", "twist", "hand", "grip" };
    bone_pose rest[MAX_BONES_PER_RIG];
    bones.skeleton = skeleton;
    pose_sample(skeleton, 0, 0, rest);
    for (int right = 0; right < 2; right++) {
        char name[24];
        for (int i = 0; i < ARM_BONES; i++) { snprintf(name, sizeof name, "%s_%c", names[i], right ? 'r' : 'l'); bones.arm[right][i] = skeleton_bone(skeleton, name); }
        for (int i = 0; i < ARM_BONES; i++) bones.rest[right][i] = bones.arm[right][i] < 0 ? v3(0, 0, 0) : rest[bones.arm[right][i]].pos;
        for (int i = 0; i < ARM_BONES; i++) if (i != TWIST) bones.arm[right][i] = maxi(bones.arm[right][i], 0);   /* older assets have no twist */
        bones.rest[right][HAND] = v3_add(bones.rest[right][TWIST], bones.rest[right][HAND]);   /* from the elbow */
        bones.leg[right] = maxi(skeleton_bone(skeleton, right ? "upper_leg_r" : "upper_leg_l"), 0);
    }
    bones.hips = maxi(skeleton_bone(skeleton, "hips"), 0);
    if (skeleton < MAX_SKELETONS) { known[skeleton] = bones; is_known[skeleton] = 1; }
}

static xform of_bone(const bone_pose *b) { return (xform){ b->pos, b->rot }; }
static const bone_pose *clip_pose(const char *name, bone_pose *out) { pose_sample(bones.skeleton, skeleton_clip(bones.skeleton, name), 0, out); return out; }
static xform grip_of(const bone_pose *clip, int right) { return of_bone(&clip[bones.arm[right][GRIP]]); }

/* Moves the hand of a finished pose to `hand`, `share` of the way */
static void reach(bone_pose *all, int right, xform hand, float share) {
    const int *b = bones.arm[right];
    if (share <= 0.001f) return;
    const xform goal = mix(of_bone(&all[b[HAND]]), hand, share);
    const float side = right ? 1.0f : -1.0f;
    vec3 joint, end; quat q[2];
    limb_bend(bones.rest[right][LOWER], bones.rest[right][HAND], all[b[UPPER]].pos, goal.p, v3(0.8f * side, -0.9f, 0.3f), &joint, &end, q);
    const float twist = limb_twist(bones.rest[right][HAND], q[1], goal.q);
    /* The hand's turn about the forearm is spread from the elbow to the wrist, like in the clips */
    const vec3 axis = v3_norm(bones.rest[right][HAND]);
    const quat wrist = quat_mul(q[1], quat_axis(axis, twist * 0.65f));
    q[1] = quat_mul(q[1], quat_axis(axis, twist * 0.2f));
    all[b[UPPER]].rot = blend(all[b[UPPER]].rot, q[0], minf(1, share * 4));
    all[b[LOWER]].pos = joint; all[b[LOWER]].rot = blend(all[b[LOWER]].rot, q[1], minf(1, share * 4));
    if (b[TWIST] >= 0) {
        all[b[TWIST]].pos = v3_add(joint, quat_rotate(all[b[LOWER]].rot, bones.rest[right][TWIST]));
        all[b[TWIST]].rot = blend(all[b[TWIST]].rot, wrist, minf(1, share * 4));
    }
    all[b[HAND]].pos = end; all[b[HAND]].rot = goal.q;
}

/* The fingers of a clip on a hand that is in place, or those of the pose carried along */
static void fingers(bone_pose *all, const bone_pose *was, int right, const bone_pose *clip, float share) {
    const int hand = bones.arm[right][HAND];
    const xform back = inv(of_bone(&was[hand]));
    const pak_skeleton *s = &g_assets.skeletons[bones.skeleton];
    for (int i = hand + 1; i <= bones.arm[right][GRIP]; i++) {
        const int parent = g_assets.bones[s->first_bone + (u32)i].parent;
        xform local = mul(inv(of_bone(&was[parent])), of_bone(&was[i]));
        if (parent == hand) local = mul(back, of_bone(&was[i]));
        if (clip) local = mix(local, of_bone(&clip[i]), share);
        const xform now = mul(of_bone(&all[parent]), local);
        all[i].pos = now.p; all[i].rot = now.q;
    }
}

/* Where things are carried or used, seen from between the shoulders like from the eye in the first person */
static int place_of(const human *h, const human_state *st, int armed, place *out) {
    const thing *k = &h->thing;
    const style_places *s = &styles[k->style];
    const int swinging = h->swing < 0.5f;
    *out = add_place(s->rest, k->rest, 1);
    switch (k->style) {
    case HOLD_TORCH: case HOLD_LAMP: if (swinging) return 0; out->p.y -= 0.08f; out->p.z += 0.1f; return 1;
    case HOLD_POWER: out->p.y -= 0.12f; return 1;
    case HOLD_HEAVY: if (swinging) return 0; *out = (place){ { 0.2f, -0.62f, -0.2f }, { 38, 52, 0 } }; return 1;
    case HOLD_SPEAR:
        if (st->draw > 0 || h->draw > 0.05f) { *out = (place){ { 0.24f, 0.02f, lerpf(-0.1f, 0.12f, h->draw) }, { 6, 0, 0 } }; return 1; }
        if (swinging) { *out = add_place(*out, held_blow(k->style, h->swing, 0.2f, 0.5f, 0), 1); return 1; }
        *out = (place){ { 0.2f, -0.55f, -0.16f }, { 24, 26, 0 } };
        return 1;
    case HOLD_KNIFE: case HOLD_BLADE: case HOLD_NOTHING:
        if (!swinging) return 0;
        if (k->style == HOLD_NOTHING) out->p.y += 0.1f;
        *out = add_place(*out, held_blow(k->style, h->swing, 0.2f, 0.5f, 0), 1);
        return 1;
    case HOLD_BOW: {
        if (!armed) return 0;
        const float tired = h->full > 0 ? 0.15f + held_tremble(h->full) : 0, tip = smoothf(0, 0.09f, h->fired) * smoothf(0.6f, 0.16f, h->fired);
        *out = (place){ { 0.03f + sinf(h->full * 21) * 0.003f * tired, -0.13f + sinf(h->full * 27) * 0.003f * tired, -0.64f }, { -12 * tip, 0, 14 } };
        return 1;
    }
    case HOLD_THROW:
        if (h->fired < 0.6f && h->held.v.count && st->held != NONE16) { *out = add_place(*out, held_blow(k->style, h->fired, 0.09f, 0.6f, 1), 1); return 1; }
        if (st->draw <= 0 && h->draw < 0.05f && !(armed && k->tip.x == 0 && st->aiming)) return 0;
        *out = add_place(*out, s->back, st->draw > 0 ? h->draw : 0.6f);
        out->p.x += 0.1f; out->p.z += 0.16f;
        return 1;
    default: return 0;
    }
}

static void arms_pose(human *h, const human_state *st, int armed, int two_hands, float dt) {
    bone_pose *all = h->body.global, was[MAX_BONES_PER_RIG], clip[MAX_BONES_PER_RIG], other[MAX_BONES_PER_RIG];
    const thing *k = &h->thing;
    const float ease = 1 - expf(-dt * 14);
    const int bow = k->style == HOLD_BOW, main = !bow, gun = k->style >= HOLD_PISTOL && k->style <= HOLD_HIP;
    memcpy(was, all, sizeof was);
    place spot = { { 0 }, { 0 } };
    const int placed = !st->dead && place_of(h, st, armed, &spot);
    const int hanging = st->dead || !(gun ? armed || two_hands : h->swing < 0.5f && k->style != HOLD_NOTHING);
    h->placed += ((placed ? 1.0f : 0.0f) - h->placed) * ease;
    h->natural += ((hanging ? 1.0f : 0.0f) - h->natural) * ease;
    const int second = bow ? armed : k->left && !st->dead && (gun ? two_hands || armed : placed || h->swing < 0.5f) && !(k->style == HOLD_SPEAR && (st->draw > 0 || h->draw > 0.05f));
    h->second += ((second ? 1.0f : 0.0f) - h->second) * ease;

    /* The held thing: as the hand hangs, as the clip wants it or at a place of its own */
    clip_pose(k->right ? k->right : styles[k->style].right, clip);
    const xform grip = grip_of(clip, main);
    const vec3 middle = v3_lerp(all[bones.arm[0][UPPER]].pos, all[bones.arm[1][UPPER]].pos, 0.5f);
    const xform eye = { v3_add(middle, v3(0, 0.25f, -0.1f)), quat_axis(v3(1, 0, 0), h->body.motion.aim) };
    xform it = mix(of_bone(&was[bones.arm[main][GRIP]]), mul(of_bone(&was[bones.arm[main][HAND]]), grip), h->natural);
    if (h->placed > 0.001f) it = mix(it, mul(eye, place_frame(spot)), h->placed);
    const int free_hand = k->style == HOLD_NOTHING;
    const float held = free_hand ? h->placed : maxf(1 - h->natural, h->placed);
    reach(all, main, mul(it, inv(grip)), held > 0.999f ? 1 : held);
    fingers(all, was, main, free_hand && h->swing > 0.5f ? 0 : clip, 1);
    it = mul(of_bone(&all[bones.arm[main][HAND]]), grip);      /* also when it was out of reach */

    if (k->left && h->second > 0.001f) {
        clip_pose(k->left, clip);
        xform at_it = { k->left_at, degrees(k->left_turn.x, k->left_turn.y, k->left_turn.z) };
        const xform grip2 = grip_of(clip, !main);
        float open = 0;
        if (bow) {
            open = smoothf(0, 0.05f, h->fired) * smoothf(0.35f, 0.9f, h->fetch);
            at_it.p.z += DRAW_LENGTH * h->pulled + 0.03f * open;
            at_it.q = NO_TURN;
        }
        xform hand = mul(mul(it, at_it), inv(grip2));
        if (!gun && !bow) {                                    /* slides along the haft as far as the arm goes */
            const vec3 from = all[bones.arm[0][UPPER]].pos;
            const float most = (v3_len(bones.rest[0][LOWER]) + v3_len(bones.rest[0][HAND])) * 0.99f;
            for (int i = 0; i < 8 && v3_dist(hand.p, from) > most; i++) { at_it.p.z += 0.045f; hand = mul(mul(it, at_it), inv(grip2)); }
        }
        if (bow) {                                             /* the next arrow comes over the shoulder */
            const xform quiver = { v3_add(all[bones.arm[1][UPPER]].pos, v3(0.06f, 0.16f, 0.1f)), hand.q };
            hand = mix(hand, quiver, smoothf(0, 1, sinf(clampf(1 - h->fetch, 0, 1) * PI_F)));
        }
        reach(all, !main, hand, h->second > 0.98f ? 1 : h->second);
        fingers(all, was, !main, clip, h->second);
        if (open > 0) { memcpy(was, all, sizeof was); fingers(all, was, !main, clip_pose("grip_open", other), open * 0.8f); }
    }
    h->held_at = it;
}

/* Everything that goes on between two pictures of what he is told to do */
static void timers(human *h, const human_state *st, float dt) {
    const int bow = h->thing.style == HOLD_BOW;
    const float draw = st->dead ? 0 : clampf(st->draw, 0, 1);
    h->swing += dt; h->fired += dt;
    if (st->swinging && !h->was_swinging) h->swing = 0;
    if ((st->shooting && !h->was_shooting) || (bow && draw <= 0 && h->draw > 0.25f && h->fired > 0.3f)) { h->fired = 0; if (bow) h->fetch = 1.3f; else if (h->thing.style == HOLD_THROW) h->spin = 26; }
    h->was_swinging = st->swinging; h->was_shooting = st->shooting;
    h->fetch = maxf(0, h->fetch - dt / 0.55f);
    h->draw += (draw - h->draw) * minf(1, dt * (draw < h->draw ? 60 : 22));
    h->pulled += (h->draw - h->pulled) * (draw < h->pulled ? 1 - expf(-dt * 7) : 1);
    h->full = h->draw > 0.96f ? h->full + dt : 0;
    h->cocked = st->empty ? 0 : minf(1, h->cocked + dt / 0.4f);
    if (h->thing.style != HOLD_THROW) return;
    for (int i = 0; i < 4; i++) {                              /* the sling is a pendulum */
        if (st->aiming) h->spin += (13 - h->spin) * dt * 0.8f;
        h->spin -= (sinf(h->whirl) * 23 + h->spin * (st->aiming ? 0.3f : 3)) * dt * 0.25f;
        h->whirl += h->spin * dt * 0.25f;
    }
}

/* --- the coat --- */
/* Its panels are pushed by the thighs, otherwise they hang and trail behind */
static void coat_follow(human *h, rig *coat, const human_state *st, vec3 pos, quat q, float dt) {
    static const char *const names[4] = { "skirt_fl", "skirt_fr", "skirt_bl", "skirt_br" };
    const int own = g_assets.models[coat->v.model].skeleton;
    const quat back = inverse(h->body.global[bones.hips].rot);
    const vec3 down = quat_rotate(back, v3(0, -1, 0)), ahead = look_dir(st->yaw, 0);
    const float hang = atan2f(-down.z, -down.y), drag = clampf(v3_dot(st->vel, ahead) * 0.07f, -0.2f, 0.4f);
    quat turns[MAX_BONES_PER_RIG];
    for (int i = 0; i < MAX_BONES_PER_RIG; i++) turns[i] = NO_TURN;
    dt = minf(dt, 0.05f);
    for (int i = 0; i < 4; i++) {
        const int right = i & 1, rear = i > 1, bone = skeleton_bone(own, names[i]);
        const vec3 leg = quat_rotate(back, quat_rotate(h->body.global[bones.leg[right]].rot, v3(0, -1, 0)));
        const float thigh = atan2f(-leg.z, maxf(-leg.y, 0.05f)), rest = hang - drag * (rear ? 1.0f : 0.6f);
        const float limit = thigh + (rear ? -0.03f : 0.03f);
        for (int low = 0; low < 2; low++) {
            float *x = &h->skirt[i][low], *v = &h->skirt_v[i][low];
            for (int n = 0; n < 4; n++) { *v += ((rest - *x) * (low ? 55.0f : 120.0f) - *v * (low ? 6.0f : 11.0f)) * dt * 0.25f; *x += *v * dt * 0.25f; }
            if (rear ? *x > limit : *x < limit) { *x = limit; *v = 0; }
            *x = clampf(*x, thigh - 1.7f, thigh + 1.7f);
        }
        /* Front and back far apart pull the side in, so it has to give way */
        const float apart = 0.22f * fabsf(h->skirt[right][0] - h->skirt[right + 2][0]), lean = asinf(clampf(leg.x, -1, 1));
        const float out = right ? clampf(lean, 0, 0.7f) + apart : clampf(lean, -0.7f, 0) - apart;
        h->splay[right] += (out - h->splay[right]) * (1 - expf(-dt * 10));
        if (bone < 0) continue;
        turns[bone] = quat_mul(quat_axis(v3(0, 0, 1), h->splay[right]), quat_axis(v3(1, 0, 0), h->skirt[i][0]));
        turns[bone + 1] = quat_axis(v3(1, 0, 0), clampf(h->skirt[i][1] - h->skirt[i][0], -0.8f, 0.8f));
    }
    rig_follow_turned(coat, &h->body, turns, pos, q, 1);
}

static int clip_of(const human *h, const human_state *st, int armed, int two_hands) {
    const style k = h->thing.style;
    const int gun = k >= HOLD_PISTOL && k <= HOLD_HIP;
    if (st->dead) return CLIP_DIE;
    if (st->airborne) return CLIP_JUMP;
    if (st->swinging && !gun) return CLIP_SWING;
    if (gun) return st->shooting ? CLIP_SHOOT : armed || two_hands ? CLIP_AIM : CLIP_IDLE;
    return k == HOLD_BOW && armed ? CLIP_AIM : CLIP_IDLE;
}

void human_show(human *h, const content *c, const human_state *st, float dt, int pose) {
    if (!h->shown) {
        *h = (human){ .shown = 1, .fresh = 1, .held_item = NONE16, .swing = 10, .fired = 10, .natural = 1 };
        h->held.slot = h->jeans.slot = h->hair.slot = h->body.slot = -1;
        for (int i = 0; i < WEAR_COUNT; i++) { h->worn[i].slot = -1; h->worn_item[i] = NONE16; }
        h->ease.hp = st->hp;
    }
    dress(h, c, st);
    timers(h, st, dt);
    const style k = h->thing.style;
    const int bow = k == HOLD_BOW, gun = k >= HOLD_PISTOL && k <= HOLD_HIP;
    const int armed = !st->dead && (st->aiming || st->shooting || (bow && h->fired < 0.45f)), two_hands = gun && k != HOLD_PISTOL && !st->dead;
    rig_motion *m = &h->body.motion;
    m->walk = WALK_SPEED;
    m->run = RUN_SPEED;
    gait_follow(m, &h->ease, st->dead ? v3(0, 0, 0) : st->vel, st->yaw, st->dead ? 0 : st->hp, dt);
    const float ease = 1 - expf(-dt * 12);
    m->crouch = lerpf(m->crouch, st->crouching && !st->dead, ease);
    m->arms = lerpf(m->arms, two_hands && !armed ? -0.6f : 0, ease);
    m->aim = lerpf(m->aim, armed ? st->pitch : 0, ease);
    m->look_pitch = lerpf(m->look_pitch, armed ? 0 : clampf(st->pitch, -0.7f, 0.6f), ease);
    const quat q = quat_yaw(st->yaw);
    h->waited += dt;
    const int posed = rig_step(&h->body, clip_of(h, st, armed, two_hands), -1, dt, pose || h->body.fade == 0 || h->fresh);
    if (posed) { find_bones(g_assets.models[h->body.v.model].skeleton); arms_pose(h, st, armed, two_hands, h->waited); }
    if (posed) h->fresh = 0;
    rig_show(&h->body, st->pos, q, 1, posed);
    rig_follow(&h->hair, &h->body, st->pos, q, 1, posed);
    rig_follow(&h->jeans, &h->body, st->pos, q, 1, posed);
    for (int i = 0; i < WEAR_COUNT; i++) {
        if (posed && i == WEAR_TORSO && wears(h, i, "wear_coat")) coat_follow(h, &h->worn[i], st, st->pos, q, h->waited);
        else rig_follow(&h->worn[i], &h->body, st->pos, q, 1, posed);
    }
    if (posed) h->waited = 0;
    h->tip_shown = 0;
    if (!h->held.v.count) return;
    const xform it = mul((xform){ st->pos, q }, h->held_at);
    const xform at_it = mul(it, h->inside);
    const int model = h->held.v.model;
    h->tip = v3_add(at_it.p, v3_mul(quat_rotate(at_it.q, v3(0, gun && h->thing.sight > 0 ? h->thing.sight * 0.6f : 0, g_assets.models[model].bounds_min[2])), h->size));
    h->tip_shown = 1;
    if (g_assets.models[model].skeleton < 0 || k == HOLD_CARRY || k == HOLD_STICK) { rig_update(&h->held, CLIP_IDLE, 0, 0, at_it.p, at_it.q, h->size, 1); return; }
    if (!posed) { rig_show(&h->held, at_it.p, at_it.q, h->size, 0); return; }
    bone_pose local[MAX_BONES_PER_RIG];
    held_pose(&h->thing, model, &(held_state){ .draw = h->draw, .fired = h->fired, .arrow = bow ? h->fetch < 0.3f : !st->empty, .cocked = h->cocked,
        .whirl = h->whirl, .down = quat_rotate(inverse(at_it.q), v3(0, -1, 0)) }, local);
    rig_apply(&h->held, local, at_it.p, at_it.q, h->size);
}
