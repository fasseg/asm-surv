#include "app/human.h"
#include "app/app.h"
#include <stdio.h>

#define HIT 0.22f                    /* seconds into a blow at which the game lets it land */
#define SEAT 0.46f                   /* a chair's seat above its feet */
#define SLIDE 0.3f                   /* seconds in which somebody who dies running comes to rest */
#define STROLL 1.5f                  /* m/s to a seat or a bed and back */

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
static const u32 eye_tints[] = { 0x060b1a, 0x0b1b38, 0x1a363d, 0x544738 };                                            /* dark brown, brown, hazel, blue-grey */
/* Which of them the choices mean with light, medium and dark skin */
static const u8 hair_of[LOOK_SKINS][LOOK_HAIR_TINTS] = { { 0, 1, 2, 3, 4, 5 }, { 0, 1, 0, 2, 1, 5 }, { 0, 1, 0, 0, 1, 5 } };
static const u8 eyes_of[LOOK_SKINS][LOOK_EYES] = { { 1, 3, 2, 0 }, { 0, 1, 0, 2 }, { 0, 0, 1, 0 } };
static const u32 shirt_tints[LOOK_SHIRTS] = { 0x2b1f1a, 0x475459, 0x12174d, 0x17291f, 0x2e5473, 0x171717, 0x38331a, 0x1a263d };
static const u32 skin_tints[2][LOOK_SKINS] = { { 0xe6ffff, 0x7a9192, 0x2c383f }, { 0xfbf9c6, 0xdef9da, 0x292c2b } };  /* of one's own arms: the backs of the hands are the body's, a test of the assets tool compares them */
enum { PART_SHIRT, PART_IRIS, PART_FACE_HAIR, PART_EYES, PART_TEETH, PART_TONGUE, PART_MOUTH, PART_SHOES };   /* of char_man_* and char_woman_*, see FORMAT.md */

static u32 hair_color(look_parts l) { return 0x80000000u | hair_tints[hair_of[l.skin][l.hair_tint]]; }
u32 look_skin_tint(look_parts l) { return TINT_INDOOR & skin_tints[l.woman][l.skin]; }
u32 look_shirt_tint(look_parts l) { return shirt_tints[l.shirt]; }

/* Whether this is worn there, in his size or in hers */
static int wears(const human *h, int slot, const char *model) {
    if (!h->worn[slot].v.count) return 0;
    const char *name = g_assets.models[h->worn[slot].v.model].name;
    const size_t n = strlen(model);
    return !strncmp(name, model, n) && (!name[n] || name[n] == '-' || !strcmp(name + n, "_w"));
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
    h->body.person.wide = l.woman;
    if (model >= 0) {
        vis_tint_part(&h->body.v, PART_SHIRT, 0x80000000u | shirt_tints[l.shirt]);
        vis_tint_part(&h->body.v, PART_IRIS, 0x80000000u | eye_tints[eyes_of[l.skin][l.eyes]]);
        vis_tint_part(&h->body.v, PART_FACE_HAIR, hair_color(l));
    }
    h->look = look; h->cover = -1; h->fresh = 1;
}

static void dress(human *h, const content *c, const human_state *st) {
    /* Who lies down to rest or sleep has put away what he held: no hatchet stands up from a bed */
    const u16 held = !st->dead && (st->asleep || st->doing == DOING_LIE) ? NONE16 : st->held;
    if (h->held_item != held) {
        rig_free(&h->held);
        h->held_item = held;
        h->fresh = 1;
        h->thing = (thing){ .style = HOLD_NOTHING };
        h->draw = h->pulled = h->full = h->fetch = h->whirl = h->spin = 0; h->fired = 10; h->cocked = !st->empty;
        const int model = held == NONE16 || c->items[held].model >= MAX_MODELS ? NONE16 : g_assets.model_of[c->items[held].model];
        h->load.deep = 0;
        if (model != NONE16) {
            const int shown = assets_carried(model);
            rig_create(&h->held, shown, TINT_DEFAULT);
            h->load.thing = h->thing = held_outside(shown, &h->load.inside, &h->load.size, &h->load.deep);
            h->inside = h->load.inside; h->size = h->load.size;
            if (h->load.deep > 0) h->thing = held_find(shown, &h->inside, &h->size);
        }
        /* From outside a pistol is aimed with the other hand around the first */
        if (h->thing.style == HOLD_PISTOL && !h->thing.left) { h->thing.left = "grip_thick"; h->thing.left_at = v3(-0.012f, -0.03f, 0.003f); }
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
        if (model >= 0) { rig_create(&h->hair, model, hair_color(l)); h->fresh = 1; }
    }
    /* What is covered would only come through where the cloth folds */
    const int bare = !wears(h, WEAR_LEGS, "wear_trousers") && !wears(h, WEAR_TORSO, "wear_hazmat") && !wears(h, WEAR_TORSO, "wear_exosuit");
    if (!bare) rig_free(&h->jeans);
    else if (!h->jeans.v.count) { rig_create(&h->jeans, assets_model(l.woman ? "wear_jeans_w" : "wear_jeans"), TINT_DEFAULT); h->fresh = 1; }
}

/* What nobody can see is not there: it would be posed and drawn like the rest. What counts is how large he is seen, so a
 * scope brings it back. Sizes are pixels to the metre */
static void leave_out(human *h, const human_state *st) {
    enum { FINE = 45, OPEN = 110 };                         /* an iris is half a pixel wide, an open mouth two pixels high */
    const float size = g.height * set.scale / (2 * tanf(g.fov * PI_F / 360) * maxf(v3_dist(st->pos, g.eye), 0.5f));
    h->fine = size > (h->fine ? FINE * 0.9f : FINE);
    h->open = size > (h->open ? OPEN * 0.9f : OPEN) || (h->fine && (st->talk > 0 || st->dead));
    const int suit = wears(h, WEAR_TORSO, "wear_hazmat") || wears(h, WEAR_TORSO, "wear_exosuit");
    const int closed = suit || (!h->fine && wears(h, WEAR_TORSO, "wear_coat"));
    const int shod = wears(h, WEAR_FEET, "wear_sandals") || wears(h, WEAR_FEET, "wear_boots") || wears(h, WEAR_FEET, "wear_boots_sealed") || suit;
    u64 out = 0;
    if (closed) out |= 1u << PART_SHIRT;
    if (!h->fine) out |= 1u << PART_IRIS | 1u << PART_EYES;
    if (!h->open) out |= 1u << PART_TEETH | 1u << PART_TONGUE | 1u << PART_MOUTH;
    if (shod) out |= 1u << PART_SHOES;
    h->fresh |= rig_leave_out(&h->body, out);
    if (wears(h, WEAR_LEGS, "wear_trousers")) h->fresh |= rig_leave_out(&h->worn[WEAR_LEGS], suit ? ~(u64)0 : 0);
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

static place between(place a, place b, float f) { return (place){ v3_lerp(a.p, b.p, f), v3_lerp(a.r, b.r, f) }; }

/* Where things are carried or used, seen from between the shoulders like from the eye in the first person */
static int place_of(const human *h, const human_state *st, int armed, place *out) {
    const thing *k = h->laden ? &h->load.thing : &h->thing;
    const style_places *s = &styles[k->style];
    const int swinging = h->blow;                              /* then the clip has the arm */
    const rig_person *p = &h->body.person;
    /* What is carried goes a little with the arm that would swing */
    const float speed = sqrtf(p->fwd * p->fwd + p->right * p->right), run = smoothf(0.4f, 4.5f, speed), step = cosf(h->body.phase * 2 * PI_F) * run;
    *out = add_place(s->rest, k->rest, 1);
    switch (k->style) {
    case HOLD_CARRY: case HOLD_STICK:                          /* before him, where one sees it: in a hanging hand it is lost */
        if (swinging || st->in_water) return 0;
        *out = add_place(h->laden ? (place){ { 0, -0.6f, -0.08f - h->load.deep }, { 0, 0, 0 } } : (place){ { 0.2f, -0.56f, -0.18f - 0.03f * step }, s->rest.r }, k->rest, 1);
        if (k->style == HOLD_STICK) out->r.x += 36;            /* upright, or one looks at its end */
        out->p.y += 0.012f * step;
        return 1;
    case HOLD_TORCH: case HOLD_LAMP:
        if (swinging) return 0;
        /* Beside the head, not in front of the face: the elbow at a right angle, the hand outside the shoulder */
        *out = (place){ { 0.36f, -0.36f - 0.02f * run, -0.18f - 0.035f * step }, { 80 - 6 * run + 5 * step, 0, -8 } };
        if (k->style == HOLD_LAMP) *out = (place){ { 0.3f, -0.6f, -0.24f - 0.03f * step }, { out->r.x + 6, 0, 0 } };   /* hangs from its handle */
        return 1;
    case HOLD_POWER:                                           /* a saw is held close, or the other hand does not get to its handle */
        out->p.y -= 0.12f;
        if (k->left) { out->p.x -= 0.1f; out->p.y -= 0.05f; out->p.z += 0.2f; }
        return 1;
    case HOLD_HEAVY: if (swinging) return 0; *out = (place){ { 0.2f, -0.62f, -0.2f }, { 38, 52, 0 } }; return 1;
    case HOLD_LONG:                                            /* across the body, the muzzle up and away */
        if (armed || st->shooting || st->doing == DOING_RELOAD) return 0;
        *out = (place){ { 0.17f + 0.015f * step, -0.62f, -0.17f }, { 34 + 3 * run, 50, 0 } };
        return 1;
    case HOLD_SPEAR:
        if (st->draw > 0 || h->draw > 0.05f) { *out = (place){ { 0.24f, 0.02f, lerpf(-0.1f, 0.12f, h->draw) }, { 6, 0, 0 } }; return 1; }
        if (swinging) return 0;
        /* Upright beside him while he stands, at the trail when he goes */
        *out = between((place){ { 0.34f, -0.5f, -0.14f }, { 84, 0, -3 } }, (place){ { 0.31f, -0.84f, -0.04f - 0.04f * step }, { 12 + 4 * step, 4, 0 } }, smoothf(0.3f, 1.8f, speed));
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
    h->laden = h->load.deep > 0 && !st->dead && !st->in_water && !h->loose && !h->blow;
    const thing *k = h->laden ? &h->load.thing : &h->thing;
    const float ease = h->snap ? 1 : 1 - expf(-dt * 14);
    const int bow = k->style == HOLD_BOW, main = !bow, gun = k->style >= HOLD_PISTOL && k->style <= HOLD_HIP;
    memcpy(was, all, sizeof was);
    place spot = { { 0 }, { 0 } };
    int placed = !st->dead && place_of(h, st, armed, &spot);
    const vec3 middle = v3_lerp(all[bones.arm[0][UPPER]].pos, all[bones.arm[1][UPPER]].pos, 0.5f);
    const xform eye = { v3_add(middle, v3(0, 0.25f, -0.1f)), quat_axis(v3(1, 0, 0), h->body.motion.aim) };
    /* A clip has the arm: what burns stays where it is carried until the hand comes up to it, the rest hangs in the hand at once */
    if (placed && h->loose) placed = (k->style == HOLD_TORCH || k->style == HOLD_LAMP) && all[bones.arm[main][HAND]].pos.y < mul(eye, place_frame(spot)).p.y - 0.04f;
    const int hanging = st->dead || h->loose || !(gun ? armed || two_hands : h->blow && k->style != HOLD_NOTHING);
    /* From one place to another it is taken, not put */
    if (placed) h->spot = h->placed < 0.02f ? spot : between(h->spot, spot, h->snap ? 1 : 1 - expf(-dt * 12));
    spot = h->spot;
    h->placed += ((placed ? 1.0f : 0.0f) - h->placed) * ease;
    h->natural += ((hanging ? 1.0f : 0.0f) - h->natural) * ease;
    const int spear = k->style == HOLD_SPEAR;                  /* carried in one hand, used with two */
    const int second = bow ? armed : k->left && !st->dead && !h->loose && (gun ? (two_hands || armed) && st->doing != DOING_RELOAD : spear ? h->blow && st->draw <= 0 && h->draw <= 0.05f : placed || h->blow);
    h->second += ((second ? 1.0f : 0.0f) - h->second) * ease;

    /* The held thing: as the hand hangs, as the clip wants it or at a place of its own */
    clip_pose(k->right ? k->right : styles[k->style].right, clip);
    const xform grip = grip_of(clip, main);
    xform it = mix(of_bone(&was[bones.arm[main][GRIP]]), mul(of_bone(&was[bones.arm[main][HAND]]), grip), h->natural);
    if (h->placed > 0.001f) it = mix(it, mul(eye, place_frame(spot)), h->placed);
    if (k->left && k->style == HOLD_POWER && h->second > 0.001f) {      /* short arms, or a blow far out: nearer until both hands are on it */
        clip_pose(k->left, other);
        const vec3 from = all[bones.arm[0][UPPER]].pos, to = mul(mul(it, (xform){ k->left_at, degrees(k->left_turn.x, k->left_turn.y, k->left_turn.z) }), inv(grip_of(other, 0))).p;
        const float far = v3_dist(to, from), most = (v3_len(bones.rest[0][LOWER]) + v3_len(bones.rest[0][HAND])) * 0.97f;
        if (far > most) it.p = v3_mad(it.p, v3_sub(from, to), (1 - most / far) * h->second);
    }
    const int free_hand = k->style == HOLD_NOTHING;
    const float held = free_hand ? h->placed : maxf(1 - h->natural, h->placed);
    reach(all, main, mul(it, inv(grip)), held > 0.999f ? 1 : held);
    fingers(all, was, main, free_hand && !h->blow ? 0 : clip, 1);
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
        if (!gun && !bow && !h->laden && k->style != HOLD_POWER) {                    /* slides along the haft as far as the arm goes */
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
        if (open > 0) { memcpy(was, all, sizeof was); fingers(all, was, !main, clip_pose("grip_open", other), open * 0.35f); }
    }
    h->held_at = it;
}

/* Everything that goes on between two pictures of what he is told to do */
static void timers(human *h, const human_state *st, float dt) {
    const int bow = h->thing.style == HOLD_BOW;
    const float draw = st->dead ? 0 : clampf(st->draw, 0, 1);
    h->swing += dt; h->fired += dt; h->told_for += dt;
    /* The same blow is told twice, by the flag and by its event, either of them first. The event has the blow's number in
       its row, the same on every screen: it is kept for the blow, or puts right one that began on a guess */
    const int echo = h->echo;
    h->echo = 0;
    if (st->blow && h->guessed && h->swing < 0.3f) { h->recast = h->chain != st->blow - 1; h->chain = (u8)(st->blow - 1); h->guessed = 0; h->echo = 1; }
    else if (st->blow) { h->told = st->blow; h->told_for = 0; }
    if (st->swinging && !h->was_swinging && !echo && h->swing > 0.1f) {
        const int known = h->told && h->told_for < 0.3f;
        h->chain = known ? (u8)(h->told - 1) : h->swing < 1.5f ? (u8)(h->chain + 1) : 0;
        h->guessed = !known; h->told = 0; h->swing = 0;
    }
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
        const float limit = thigh + (rear ? -0.03f : 0.08f + 0.06f * smoothf(0.4f, 0.9f, thigh - hang));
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
        /* Open in front: what a thigh lifts lies on it, only what hangs is spread */
        const float spread = rear ? 1 : 1 - 0.6f * sinf(clampf(h->skirt[i][0] - hang, 0, PI_F * 0.5f));
        /* Higher than the one beside it, it lies further in: the slit would show the top of the thigh */
        const float in = rear ? 0 : 0.3f * smoothf(0.3f, 1.1f, h->skirt[i][0] - h->skirt[!right][0]);
        turns[bone] = quat_mul(quat_axis(v3(1, 0, 0), h->skirt[i][0]), quat_axis(v3(0, 0, 1), h->splay[right] * spread - (right ? in : -in)));
        turns[bone + 1] = quat_axis(v3(1, 0, 0), clampf(h->skirt[i][1] - h->skirt[i][0], -0.8f, 0.8f));
    }
    rig_follow_turned(coat, &h->body, turns, pos, q, 1);
}

/* --- what he does --- */
static const pak_clip *named(const human *h, const char *name) { return rig_clip(&h->body, name); }
static float length(const pak_clip *c) { return c ? (float)(c->frame_count - 1) / 30 : 0; }

/* The way into something, then staying in it */
static rig_part chain(const human *h, const char *in, const char *stay, float t) {
    const pak_clip *a = named(h, in), *b = named(h, stay);
    if (a && (t < length(a) || !b)) return (rig_part){ a, t };
    return (rig_part){ b, t - length(a) };
}

/* Which blow, by what is held. Those with a choice take them in turn by the blow's number in its row */
static const pak_clip *blow_of(const human *h) {
    static const char *const blows[HOLD_COUNT][3] = {
        [HOLD_NOTHING] = { "punch_1", "punch_2", "punch_3" }, [HOLD_KNIFE] = { "stab", "swing_1h_1", "stab" }, [HOLD_BLADE] = { "swing_1h_1", "swing_1h_3", "swing_1h_1" },
        [HOLD_STICK] = { "swing_1h_1", "swing_1h_2", "swing_1h_1" }, [HOLD_HAFT] = { "swing_1h_2", "swing_1h_1", "swing_1h_2" },
        [HOLD_HEAVY] = { "swing_2h_2", "swing_2h_1", "swing_2h_2" }, [HOLD_SPEAR] = { "stab", "stab", "stab" },
    };
    const u32 pick = h->chain % 3u;
    const char *name = blows[h->thing.style][pick];
    const pak_clip *c = name ? named(h, name) : 0;
    return c ? c : named(h, "swing");
}

/* Where a clip has the hips, the head and the middle of the feet at its start, in the body's space */
typedef struct lay { const pak_clip *clip; vec3 hips, head, feet; } lay;
static const lay *lay_of(const human *h, const pak_clip *clip) {
    static lay known[8];
    static int next;
    for (int i = 0; i < 8; i++) if (known[i].clip == clip) return &known[i];
    const int skeleton = g_assets.models[h->body.v.model].skeleton;
    bone_pose local[MAX_BONES_PER_RIG], all[MAX_BONES_PER_RIG];
    pose_sample(skeleton, clip, 0, local);
    pose_global(skeleton, local, 0, all);
    lay *l = &known[next++ % 8];
    const int head = skeleton_bone(skeleton, "head"), left = skeleton_bone(skeleton, "foot_l"), right = skeleton_bone(skeleton, "foot_r");
    *l = (lay){ clip, all[0].pos, all[maxi(head, 0)].pos, v3_lerp(all[maxi(left, 0)].pos, all[maxi(right, 0)].pos, 0.5f) };
    return l;
}

/* From where a clip ends to where the next one begins, when the second goes on as the first left off: the hips of both */
static xform settles(const human *h, const pak_clip *in, const pak_clip *stay) {
    static struct { const pak_clip *in, *stay; xform by; } known[16];
    static int next;
    for (int i = 0; i < 16; i++) if (known[i].in == in && known[i].stay == stay) return known[i].by;
    const int skeleton = g_assets.models[h->body.v.model].skeleton;
    bone_pose local[MAX_BONES_PER_RIG], all[MAX_BONES_PER_RIG];
    pose_sample(skeleton, in, length(in), local);
    pose_global(skeleton, local, 0, all);
    const xform ends = of_bone(&all[0]);
    pose_sample(skeleton, stay, 0, local);
    pose_global(skeleton, local, 0, all);
    const int i = next++ % 16;
    known[i].in = in; known[i].stay = stay; known[i].by = mul(of_bone(&all[0]), inv(ends));
    return known[i].by;
}

/* A bed is got into from its side: which bed it is, the side that is nearer to where he stood and free, and where he
   stands there. `lain` is where the body is put when it lies. Without all that he lies down as on the ground.
   The clips: in, out, and out in a hurry. */
static const char *const bed_clips[2][3][2] = { { { "bed_in", "bed_in_l" }, { "bed_out", "bed_out_l" }, { "bed_up", "bed_up_l" } },
                                                { { "roll_in", "roll_in_l" }, { "roll_out", "roll_out_l" }, { "roll_up", "roll_up_l" } } };
static int bed_under(const human_state *st) {
    const sim *s = g.s;
    for (int i = 0; i < s->piece_top; i++) {
        const piece *q = &s->pieces[i];
        if (q->used && q->def < s->c->piece_count && s->c->pieces[q->def].device == DEVICE_BED && fabsf(q->pos.x - st->pos.x) + fabsf(q->pos.z - st->pos.z) < 0.3f && fabsf(q->pos.y - st->pos.y) < 1.5f) return i;
    }
    return -1;
}
static void bedside(human *h, const human_state *st, xform lain, const pak_clip *sleep) {
    const sim *s = g.s;
    const int bed = bed_under(st);
    h->bed = 0;
    if (bed < 0 || !sleep) return;
    const piece *const q = &s->pieces[bed];
    const model_def *const shape = s->c->pieces[q->def].model < s->c->model_count ? &s->c->models[s->c->pieces[q->def].model] : 0;
    const int roll = st->pos.y - q->pos.y < 0.3f;
    h->cot = (xform){ q->pos, quat_yaw(q->yaw) }; h->cot_half[0] = 0.5f; h->cot_half[1] = 1;
    if (shape && shape->box_count) {
        const box *const b = &s->c->boxes[shape->box_first];
        h->cot.p = v3_add(q->pos, quat_rotate(h->cot.q, v3(b->center.x, 0, b->center.z))); h->cot_half[0] = b->half.x; h->cot_half[1] = b->half.z;
    }
    float least = 1e9f;
    for (int left = 0; left < 2; left++) {
        const pak_clip *in = named(h, bed_clips[roll][0][left]);
        if (!in || !named(h, bed_clips[roll][1][left])) continue;
        const xform at = mul(lain, settles(h, in, sleep));
        u32 found[4];
        const int n = phys_sphere(s->phys, v3_add(at.p, v3(0, 1.1f, 0)), 0.2f, BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE), found, 4);
        int blocked = 0;
        for (int k = 0; k < n; k++) blocked |= found[k] != q->body;
        const float far = v3_dist(at.p, h->stood.p) + (blocked ? 100.0f : 0);
        if (far < least) { least = far; h->bed = (u8)(1 + roll); h->bed_left = (u8)left; h->edge = at; }
    }
    /* The clips stand him beside the bed on its own level. On a slope the ground there is higher or lower */
    ray_hit hit;
    float under = terrain_floor(s->ground, v3_add(h->edge.p, v3(0, 0.9f, 0)));
    if (phys_raycast(s->phys, v3_add(h->edge.p, v3(0, 0.9f, 0)), v3(0, -1, 0), 1.5f, BODY_SOLID, q->body, &hit)) under = maxf(under, h->edge.p.y + 0.9f - hit.t);
    h->drop = h->bed ? clampf(h->edge.p.y - under, -0.6f, 0.8f) : 0;
}
/* Beside the bed he stands on the ground that is there and comes onto the bed's level as he gets in. in: 0 beside it .. 1 in it */
static xform by_bed(const human *h, float in) { xform at = h->edge; at.p.y -= h->drop * (1 - in); return at; }

/* Does the straight way between two places lead across the bed? Both in the bed's own space, x across and z along it */
static int crosses(const float half[2], vec3 a, vec3 b) {
    const float from[2] = { a.x, a.z }, by[2] = { b.x - a.x, b.z - a.z };
    float t0 = 0, t1 = 1;
    for (int i = 0; i < 2; i++) {
        const float edge = half[i] + 0.08f;
        if (fabsf(by[i]) < 1e-5f) { if (fabsf(from[i]) >= edge) return 0; continue; }
        const float p = (-edge - from[i]) / by[i], q = (edge - from[i]) / by[i];
        t0 = maxf(t0, minf(p, q)); t1 = minf(t1, maxf(p, q));
        if (t0 >= t1) return 0;
    }
    return 1;
}
static float flat(vec3 a, vec3 b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

/* The corners of his bed to go round on the way between two places, the shortest way that is free */
static void route(human *h, vec3 from, vec3 to) {
    h->rounds = 0;
    if (!h->bed) return;
    const quat back = inverse(h->cot.q);
    const vec3 a = quat_rotate(back, v3_sub(from, h->cot.p)), b = quat_rotate(back, v3_sub(to, h->cot.p));
    const float *const half = h->cot_half;
    if (!crosses(half, a, b)) return;
    vec3 corner[4], world[4];
    float cost[4], least = 1e9f;
    for (int i = 0; i < 4; i++) {
        u32 found[1];
        corner[i] = v3((i & 1 ? 1 : -1) * (half[0] + 0.3f), 0, (i & 2 ? 1 : -1) * (half[1] + 0.3f));
        world[i] = v3_add(h->cot.p, quat_rotate(h->cot.q, corner[i]));
        cost[i] = phys_sphere(g.s->phys, v3_add(world[i], v3(0, 1.1f, 0)), 0.2f, BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE), found, 1) ? 100.0f : 0;
    }
    for (int i = 0; i < 4; i++) for (int k = -1; k < 4; k++) {
        if (k == i) continue;
        const vec3 last = corner[k < 0 ? i : k];
        if (crosses(half, a, corner[i]) || crosses(half, last, b) || (k >= 0 && crosses(half, corner[i], last))) continue;
        const float way = flat(a, corner[i]) + cost[i] + (k < 0 ? 0 : flat(corner[i], last) + cost[k]) + flat(last, b);
        if (way < least) { least = way; h->rounds = k < 0 ? 1 : 2; h->round[0] = world[i]; h->round[1] = world[k < 0 ? i : k]; }
    }
}

/* A step on that way. Returns the metres that are left of it */
static float step_on(human *h, vec3 *at, vec3 end, float step) {
    while (h->rounds && flat(*at, h->round[0]) <= step + 0.02f) {
        step = maxf(step - flat(*at, h->round[0]), 0);
        at->x = h->round[0].x; at->z = h->round[0].z;
        h->round[0] = h->round[1]; h->rounds--;
    }
    const vec3 next = h->rounds ? h->round[0] : end;
    const float far = flat(*at, next), go = minf(step, far);
    if (far > 1e-4f) { at->x += (next.x - at->x) / far * go; at->z += (next.z - at->z) / far * go; }
    return far - go + (h->rounds ? (h->rounds > 1 ? flat(h->round[0], h->round[1]) : 0) + flat(h->round[h->rounds - 1], end) : 0);
}

static float yaw_of(quat q) { const vec3 ahead = quat_rotate(q, v3(0, 0, -1)); return atan2f(-ahead.x, -ahead.z); }

/* The body goes on towards `goal` from where it was shown last: at a stroll that begins and ends gently, or after somebody
   who is off already at `speed`, faster than he goes. It looks where it goes, and at the end where it shall look there.
   Returns whether it has arrived */
static int walk_on(human *h, xform *shown, xform goal, float speed, float dt) {
    vec3 at = h->stood.p;
    const float was = step_on(h, &at, goal.p, 0), ends = yaw_of(goal.q);
    const vec3 next = h->rounds ? h->round[0] : goal.p;
    h->went_for += dt;
    const float pace = h->hurry ? maxf(speed + 3.5f, 4) : minf(minf(STROLL, 0.3f + 4 * h->went_for), 0.25f + 3 * was);
    const float left = step_on(h, &at, goal.p, pace * dt);
    at.y = lerpf(at.y, goal.p.y, was > 1e-3f ? clampf((was - left) / was, 0, 1) : 1);
    const float want = was > (h->hurry ? 1.2f : 0.45f) && flat(h->stood.p, next) > 0.05f ? atan2f(h->stood.p.x - next.x, h->stood.p.z - next.z) : ends;
    const float rate = (h->hurry ? 14 : 7) * dt;
    h->heads += clampf(remainderf(want - h->heads, 2 * PI_F), -rate, rate);
    *shown = (xform){ at, quat_yaw(h->heads) };
    return h->hurry ? left < 0.12f : left < 0.03f && fabsf(remainderf(ends - h->heads, 2 * PI_F)) < 0.06f;
}

/* Who dies on the way: how far the body still gets, not through a wall and not over an edge, and which way it falls */
static void carried_on(human *h, const human_state *st) {
    const float speed = v3_len(h->went);
    h->slide = v3(0, 0, 0); h->falls = 0;
    if (speed < 1.2f || st->in_water || st->airborne) return;
    const vec3 way = v3_mul(h->went, 1 / speed), ahead = look_dir(st->yaw, 0);
    const u32 solid = BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE) | BODY_BIT(BODY_NODE);
    float far = minf(speed, 4.5f) * SLIDE;
    ray_hit hit;
    h->falls = v3_dot(way, ahead) > -0.3f ? 1 : 2;
    if (phys_raycast(g.s->phys, v3_add(st->pos, v3(0, 0.9f, 0)), way, far + 0.6f, solid, PHYS_NONE, &hit)) far = maxf(0, hit.t - 0.6f);
    const vec3 end = v3_mad(st->pos, way, far);
    if (!phys_raycast(g.s->phys, v3_add(end, v3(0, 0.7f, 0)), v3(0, -1, 0), 1.3f, solid, PHYS_NONE, &hit)) return;
    h->slide = v3_sub(hit.pos, st->pos);
}

/* His eyes go to whoever is near and in front of him */
static void gaze(human *h, const human_state *st, float dt) {
    float yaw = 0, pitch = clampf(st->pitch, -0.6f, 0.6f) * 0.3f, best = 6 * 6;
    if (g.s && !st->dead && !st->asleep) for (u32 i = 0; i < MAX_PLAYERS; i++) {
        const player *o = &g.s->players[i];
        if (!o->used || o->life.dead) continue;
        const vec3 to = v3_sub(o->body.pos, st->pos);
        const float d = to.x * to.x + to.z * to.z;
        if (d < 0.2f || d > best || fabsf(to.y) > 3) continue;  /* not himself */
        const float away = remainderf(atan2f(-to.x, -to.z) - st->yaw, 2 * PI_F);
        if (fabsf(away) > 1.3f) continue;
        best = d; yaw = away; pitch = clampf(atan2f(to.y, sqrtf(d)), -0.4f, 0.4f);
    }
    if (g.s && !st->dead && !st->asleep) for (u32 i = 0; i < MAX_CREATURES; i++) {   /* and to people who are nobody's */
        const creature *o = &g.s->creatures[i];
        if (!o->used || o->mode == CM_DEAD || g.s->c->creatures[o->def].mind != MIND_HUMAN) continue;
        const vec3 to = v3_sub(o->body.pos, st->pos);
        const float d = to.x * to.x + to.z * to.z;
        if (d < 0.2f || d > best || fabsf(to.y) > 3) continue;
        const float away = remainderf(atan2f(-to.x, -to.z) - st->yaw, 2 * PI_F);
        if (fabsf(away) > 1.3f) continue;
        best = d; yaw = away; pitch = clampf(atan2f(to.y, sqrtf(d)), -0.4f, 0.4f);
    }
    const float ease = 1 - expf(-dt * 5);
    h->gaze_yaw = lerpf(h->gaze_yaw, yaw, ease);
    h->gaze_pitch = lerpf(h->gaze_pitch, pitch, ease);
}

/* An upper clip for somebody whose hands may be full, by what it needs of them */
enum { BY_ONE /* one hand: the free one does it */, BY_TWO /* both: what is long or burns stays out of it */,
       BY_WORK /* the free hand works */, BY_ALL /* the clip has both arms whatever they hold */, BY_NONE /* the arms stay as they are */,
       BY_BOTH /* both, and what is held goes along: only what burns stays where it is */,
       BY_CLAP /* both hands if they are empty, else the free one slaps the thigh */ };
static rig_part by_hands(human *h, const char *name, float time, int way) {
    const style k = h->thing.style;
    const int bow = k == HOLD_BOW, full = k != HOLD_NOTHING, burns = k == HOLD_TORCH || k == HOLD_LAMP;
    const int lengthy = k == HOLD_HEAVY || k == HOLD_SPEAR || k == HOLD_POWER || k == HOLD_LONG || k == HOLD_HIP;
    if (way == BY_CLAP) { way = full && named(h, "clap_one") ? BY_ONE : BY_TWO; if (way == BY_ONE) name = "clap_one"; }
    rig_part part = { named(h, name), time, 0 };
    if (way == BY_NONE) { part.keep = 3; return part; }
    int holds = full && (way == BY_ONE || way == BY_WORK || (way == BY_TWO && (lengthy || burns)) || (way == BY_BOTH && burns));
    if (holds && way == BY_ONE && !bow) {                      /* things are in the right hand, the bow in the left */
        char left[24];
        snprintf(left, sizeof left, "%s_l", name);
        const pak_clip *c = named(h, left);
        if (c) part.clip = c; else holds = 0;
    }
    if (holds) part.keep = bow ? 1 : 2;
    /* What takes two hands comes down to one. A torch stays where it is carried unless the clip has its arm */
    h->loose = full && !(holds && burns);
    return part;
}

/* Says what the body does besides going, and returns where it is put: on a seat and in a bed it is not where it stands */
static xform acts(human *h, const human_state *st, int armed, int two_hands, float dt) {
    rig_person *p = &h->body.person;
    const style k = h->thing.style;
    const int bow = k == HOLD_BOW, gun = k >= HOLD_PISTOL && k <= HOLD_HIP;
    const int emote = st->doing == DOING_EMOTE ? st->doing_arg : -1;
    const int lying = !st->dead && (st->asleep || st->doing == DOING_LIE), sitting = !st->dead && (st->doing == DOING_SIT || emote == EMOTE_SIT);
    /* At the top of a jump nothing moves up or down for a moment: still in the air */
    h->aloft = st->airborne ? 0.2f : h->aloft - dt;
    /* Beside a bed on a slope the game sets him down above the ground: he gets out of it all the same, that is no fall */
    const int leaves = h->bed && ((h->was_lying && !lying) || (h->rise == 2 && h->moved < 0.6f));
    const int flying = h->aloft > 0 && (st->airborne || fabsf(st->vel.y) > 0.05f) && !st->dead && !st->in_water && !lying && !sitting && !leaves;
    /* Up to the chest in water he still walks on the bottom */
    const float depth = SEA_LEVEL + g.s->weather.flood - st->pos.y;
    const int afloat = st->in_water && depth > 1.1f;
    xform stand = { st->pos, quat_yaw(st->yaw) };
    rig_part whole = { 0 }, upper = { 0 };
    h->loose = lying;                                          /* nothing is carried there */
    const pak_clip *c;
    float legs = 1;

    if (st->dead && !h->was_dead) {
        h->dead_for = h->came ? 30 : 0;                        /* whoever comes later finds him lying */
        if (h->came) { h->slide = v3(0, 0, 0); h->falls = 0; } else carried_on(h, st);
    }
    if (!st->dead) h->went = v3_lerp(h->went, v3(st->vel.x, 0, st->vel.z), 1 - expf(-dt * 12));
    h->was_dead = st->dead;
    h->dead_for += dt; h->hit_for += dt; h->landed += dt;
    if (st->hits != h->hits_seen) {
        if (!h->came && !st->dead) { h->hit_for = 0; h->hit_way = st->hit_from & 3; }
        h->hits_seen = st->hits;
    }
    if (flying) {
        if (!h->was_air) h->air = h->fell = 0;
        h->air += dt;
        h->fell = maxf(h->fell, -st->vel.y);
    } else if (h->was_air) h->landed = 0;
    h->was_air = (u8)flying;
    const float speed = sqrtf(st->vel.x * st->vel.x + st->vel.z * st->vel.z);
    h->swimming = afloat && (speed > 0.9f || (h->swimming && speed > 0.4f));
    h->afloat = lerpf(h->afloat, h->swimming && !st->dead, 1 - expf(-5 * dt));

    const int bed = lying && st->doing == DOING_LIE && st->doing_arg;
    const char *const asleep = bed || !named(h, "sleep_ground") ? "sleep" : "sleep_ground";
    if (st->dead) {
        static const char *const deaths[] = { "die", "die_2", "die_3", "knockback" };
        /* Who was going falls the way he went: one of them falls on his face, the others on the back */
        if (!(c = named(h, h->falls ? h->falls == 1 ? "die_2" : "die" : deaths[st->hits & 3]))) c = named(h, "die");
        whole = (rig_part){ c, h->dead_for };
        stand.p = v3_mad(stand.p, h->slide, 1 - expf(-h->dead_for / SLIDE));
    } else if (lying) {
        /* A bed is lain in straight and in its middle. The ground is lain on where he stands, with a knee up */
        whole = chain(h, "lie_in", asleep, st->doing == DOING_LIE && !h->came ? st->doing_time : 99);
        if (bed && (c = named(h, asleep))) {                   /* the head where he looked, the middle of him in the middle */
            const lay *l = lay_of(h, c);
            const vec3 along = v3_sub(l->head, l->feet), middle = v3_lerp(l->head, l->feet, 0.5f);
            stand.q = quat_yaw(st->yaw - atan2f(-along.x, -along.z));
            stand.p = v3_sub(st->pos, quat_rotate(stand.q, v3(middle.x, -0.05f, middle.z)));
        }
    } else if (st->doing == DOING_SIT) {
        whole = chain(h, "sit_in", "sit", st->doing_time);
        if ((c = named(h, "sit"))) {
            const lay *l = lay_of(h, c);
            stand.p = v3_sub(st->pos, quat_rotate(stand.q, v3(l->hips.x, l->hips.y - 0.1f - SEAT, l->hips.z)));
        }
    } else if (emote == EMOTE_SIT) whole = chain(h, "sit_ground_in", "sit_ground", h->came ? 99 : st->doing_time);
    else if (afloat) whole = (rig_part){ named(h, h->swimming ? "swim" : "tread"), g.time };
    else if (flying) {
        c = named(h, "jump_start");
        /* The clip bends the knees first, which is over when the feet have left the ground */
        whole = c && st->vel.y > 0 && h->air + 0.4f < length(c) ? (rig_part){ c, h->air + 0.4f } : (rig_part){ named(h, "fall"), h->air };
    }
    /* The game puts him on a seat or in a bed at once, and back beside it. The body walks to where its clip begins and
       only then sits down; it gets up where it is and walks to where he stands by now, unless he is sent off before */
    const int on = lying || st->doing == DOING_SIT, squats = emote == EMOTE_SIT && !on && !st->dead;
    const float jump = sqrtf((stand.p.x - h->stood.p.x) * (stand.p.x - h->stood.p.x) + (stand.p.z - h->stood.p.z) * (stand.p.z - h->stood.p.z));
    /* He is shown in his bed a frame or two after the game has put him there: the bed is looked for that long */
    h->sought = bed && !h->was_bed ? h->sought + dt : 0;
    const int there = bed && !h->was_bed && bed_under(st) >= 0;
    if (on != h->was_resting || there) {
        const int sudden = h->came || st->dead || jump > 8;
        /* Out of a bed the way he got in, if he got that far */
        const int settled = h->moved > h->way + 0.5f, lain = h->bed && settled;
        h->rise = !on && !sudden ? !settled ? 3 : 1 + h->was_lying : 0;
        h->from = h->rise == 2 && lain ? by_bed(h, 0) : h->stood; h->moved = sudden ? 99 : 0;
        if (on || !lain || h->rise != 2) h->bed = 0;
        if (there) bedside(h, st, stand, named(h, asleep));
        /* A bed is walked up to at its side, a seat to where its clip begins */
        h->going = on && !sudden; h->way = h->going ? 1e9f : 0; h->hurry = 0; h->went_for = 0; h->heads = yaw_of(h->stood.q);
        if (h->going) route(h, h->stood.p, h->bed ? by_bed(h, 0).p : stand.p);
    } else if (h->was_ground && !squats && !on && !st->dead && !h->came && !h->rise) { h->rise = 4; h->from = h->stood; h->moved = 0; h->going = h->hurry = 0; }
    if (!bed && on) h->bed = 0;                                /* the bed is gone from under him */
    h->was_resting = (u8)on; h->was_lying = (u8)lying; h->was_ground = (u8)squats; h->was_bed = (u8)(bed && (h->was_bed || there || h->sought > 0.5f));
    h->moved += dt;
    h->walks = 0;
    xform walked;
    if (on) {
        const pak_clip *const in = h->bed ? named(h, bed_clips[h->bed - 1][0][h->bed_left]) : 0;
        /* At a walk. The clip begins when the body has arrived */
        if (h->going && walk_on(h, &walked, h->bed ? by_bed(h, 0) : stand, 0, dt)) { h->going = 0; h->way = h->moved; }
        if (h->going) { stand = walked; whole = (rig_part){ 0 }; h->walks = 1; }
        else if (in && h->moved - h->way < length(in)) { whole = (rig_part){ in, h->moved - h->way }; stand = by_bed(h, smoothf(0.25f, 0.6f, (h->moved - h->way) / length(in))); }
        else if (in) whole = (rig_part){ named(h, asleep), h->moved - h->way - length(in), .cut = 1 };
        else if (h->moved < 90) whole = chain(h, lying ? "lie_in" : "sit_in", lying ? asleep : "sit", h->moved - h->way);
    } else if (h->rise) {
        c = h->rise == 3 ? 0 : named(h, h->rise == 4 ? "sit_ground_out" : h->rise == 1 ? "sit_out" : h->bed ? bed_clips[h->bed - 1][1][h->bed_left] : "lie_out");
        const float up = length(c);
        /* Who is sent off while he gets up does it in a hurry, out of a bed in one move, and runs after himself */
        if (speed > 0.4f) h->hurry = 1;
        const pak_clip *const quick = h->hurry && h->rise == 2 && h->bed ? named(h, bed_clips[h->bed - 1][2][h->bed_left]) : 0;
        const float rate = !h->hurry ? 1 : quick && length(quick) > 0.1f ? up / length(quick) : 1.6f;
        if (st->dead || whole.clip) h->rise = 0;
        else if (h->moved < up) h->moved += dt * (rate - 1);
        if (h->rise && h->moved < up) { whole = (rig_part){ quick ? quick : c, quick ? h->moved / rate : h->moved, .cut = h->rise == 2 && h->bed && p->wholes[0].clip != c && p->wholes[0].clip != quick }; stand = h->rise == 2 && h->bed ? by_bed(h, smoothf(0.6f, 0.2f, h->moved / up)) : h->from; }
        else if (h->rise) {
            if (!h->going) { h->going = 1; h->went_for = 0; h->heads = yaw_of(h->from.q); route(h, h->from.p, stand.p); }
            if (walk_on(h, &walked, stand, speed, dt)) h->rise = 0;
            else { stand = walked; h->walks = 1; }
        }
        if (!h->rise) { h->bed = 0; h->going = 0; }
    }
    /* The legs go by how the body is moved meanwhile */
    const vec3 ahead = quat_rotate(stand.q, v3(0, 0, -1));
    h->goes = dt > 0 ? v3_mul(v3_sub(stand.p, h->stood.p), 1 / dt) : v3(0, 0, 0);
    h->faces = atan2f(-ahead.x, -ahead.z);
    h->stood = stand;

    /* A blow lands when the game says so, whatever its clip takes to get there */
    if ((st->swinging && h->swing == 0) || (h->recast && h->blow_clip)) h->blow_clip = gun || bow || k == HOLD_THROW ? 0 : blow_of(h);
    h->recast = 0;
    float blow = h->swing;
    if (h->blow_clip && h->blow_clip->speed) {
        const float mark = (float)h->blow_clip->speed * 0.001f;
        blow = h->swing < HIT ? h->swing * mark / HIT : mark + h->swing - HIT;
    }
    h->blow = h->blow_clip && !st->dead && !lying && blow < length(h->blow_clip);
    if (!h->blow) h->blow_clip = 0;

    static const char *const hits[4] = { "hit_front", "hit_right", "hit_back", "hit_left" };
    static const char *const reloads[] = { [RELOAD_MAGAZINE] = "reload_mag", [RELOAD_ROUNDS] = "reload_rounds", [RELOAD_BREECH] = "reload_breech" };
    static const u8 emote_way[EMOTE_COUNT] = { [EMOTE_WAVE] = BY_ONE, [EMOTE_POINT] = BY_ONE, [EMOTE_SALUTE] = BY_ONE, [EMOTE_CHEER] = BY_ALL, [EMOTE_CLAP] = BY_CLAP,
                                               [EMOTE_SHRUG] = BY_BOTH, [EMOTE_DANCE] = BY_BOTH, [EMOTE_TALK] = BY_TWO, [EMOTE_YES] = BY_NONE, [EMOTE_NO] = BY_NONE };
    if (st->dead || lying) { }
    /* A blow moves the whole of somebody who stands: a step away from it. Who is going only stumbles, see human_show */
    else if (((c = named(h, hits[h->hit_way])) || (c = named(h, "hit"))) && h->hit_for < length(c)) upper = (rig_part){ c, h->hit_for };
    else if (h->blow) upper = (rig_part){ h->blow_clip, blow };
    else if (st->doing == DOING_RELOAD) { upper = (rig_part){ named(h, reloads[h->thing.reload <= RELOAD_BREECH ? h->thing.reload : 0]), st->doing_time }; legs = 0; }
    else if (gun && st->shooting) upper = (rig_part){ named(h, "shoot"), h->fired, .cut = h->snap };
    else if (armed && (gun || bow)) upper = (rig_part){ named(h, "aim"), g.time };
    else if (emote >= 0 && emote != EMOTE_SIT) upper = by_hands(h, emote_names[emote], st->doing_time, emote_way[emote]);
    else if (st->doing == DOING_PICKUP || st->doing == DOING_EAT || st->doing == DOING_DRINK) {   /* in the time the game gives them */
        const char *const name = st->doing == DOING_PICKUP ? "pickup" : st->doing == DOING_EAT ? "eat" : "drink";
        /* What is eaten is what is in the hand, if anything is that can be */
        upper = by_hands(h, name, 0, st->doing != DOING_PICKUP && k == HOLD_CARRY ? BY_ALL : BY_ONE);
        upper.time = st->doing_time * length(upper.clip) / doing_seconds[st->doing];
    }
    else if (st->doing == DOING_WORK) {
        upper = st->doing_arg ? by_hands(h, "work", st->doing_time, BY_WORK) : chain(h, "kneel_in", "work_kneel", st->doing_time);
        if (!st->doing_arg) upper.keep = by_hands(h, "work_kneel", 0, BY_WORK).keep;
    }
    else if (two_hands && k != HOLD_LONG) upper = (rig_part){ named(h, "aim"), g.time };   /* held low, see human_show */
    else if ((c = named(h, h->fell > 9 ? "land_hard" : "land")) && h->landed < length(c)) upper = (rig_part){ c, h->landed };
    p->whole = whole; p->upper = upper; p->legs = legs;

    const float dist = v3_dist(st->pos, g.eye), ease = 1 - expf(-dt * 10);
    p->far = dist > 45;
    /* Out of a bed the feet are on it at first, which is no ground to put them on */
    p->holds = h->held.v.count > 0;
    p->feet = dist < 25 && !st->dead && ((!lying && !sitting) || h->walks) && !st->in_water && !flying && !(h->rise == 2 && h->bed && !h->walks);
    p->who = hash_u32(st->look);
    gaze(h, st, dt);
    h->talk = lerpf(h->talk, !st->dead && (st->talk > 0 || st->doing == DOING_EAT), ease);
    p->talk = h->talk;
    p->shut = lerpf(p->shut, st->dead || (st->asleep && !h->walks), ease);   /* nobody walks to bed with his eyes shut */
    p->brows = st->dead ? 0 : 8 * smoothf(0.6f, 0.1f, h->hit_for);
    p->eye_yaw = h->gaze_yaw * 0.6f; p->eye_pitch = h->gaze_pitch;
    /* A swimmer lies in the water with the head out of it */
    if (h->afloat > 0.01f && (c = named(h, "swim"))) stand.p.y += h->afloat * clampf(depth + 0.05f - lay_of(h, c)->head.y, 0, 1);
    return stand;
}

void human_show(human *h, const content *c, const human_state *st, float dt, int pose) {
    if (!h->shown) {
        *h = (human){ .shown = 1, .fresh = 1, .came = 1, .held_item = NONE16, .swing = 10, .fired = 10, .natural = 1, .landed = 10, .hit_for = 10, .hits_seen = st->hits, .moved = 1 };
        h->held.slot = h->jeans.slot = h->hair.slot = h->body.slot = -1;
        for (int i = 0; i < WEAR_COUNT; i++) { h->worn[i].slot = -1; h->worn_item[i] = NONE16; }
        h->ease.hp = st->hp;
    }
    dress(h, c, st);
    leave_out(h, st);
    timers(h, st, dt);
    const style k = h->thing.style;
    const int bow = k == HOLD_BOW, gun = k >= HOLD_PISTOL && k <= HOLD_HIP;
    /* No shot leaves a lowered gun: with the first one it is up at once, and it stays up for a moment after the last */
    h->snap = gun && st->shooting && h->fired == 0 && !st->dead;
    const int armed = !st->dead && (st->aiming || st->shooting || (bow && h->fired < 0.45f) || (gun && h->fired < 0.9f)), two_hands = gun && k != HOLD_PISTOL && !st->dead;
    rig_motion *m = &h->body.motion;
    const int rests = st->dead || st->asleep || st->doing == DOING_LIE || st->doing == DOING_SIT || (st->doing == DOING_EMOTE && st->doing_arg == EMOTE_SIT);
    m->walk = 1.6f; m->run = 4;                                /* only says that he goes by his clips' own speeds */
    gait_follow(m, &h->ease, h->walks ? h->goes : rests ? v3(0, 0, 0) : st->vel, h->walks ? h->faces : st->yaw, st->dead ? 0 : st->hp, dt);
    const float ease = h->snap ? 1 : 1 - expf(-dt * 12);
    /* A blow makes the knees of somebody who is going give for a moment */
    const int stumbles = h->hit_for < 0.2f && !st->dead && st->vel.x * st->vel.x + st->vel.z * st->vel.z > 1;
    m->crouch = lerpf(m->crouch, st->dead ? 0 : stumbles ? 0.65f : st->crouching, 1 - expf(-dt * (stumbles ? 14 : 8)));
    m->arms = lerpf(m->arms, two_hands && !armed && k != HOLD_LONG ? -0.6f : 0, ease);   /* a rifle has a place of its own to rest, see place_of */
    m->aim = lerpf(m->aim, armed ? st->pitch : 0, ease);
    const xform stand = acts(h, st, armed, two_hands, dt);
    h->came = 0;
    const vec3 pos = stand.p;
    const quat q = stand.q;
    m->look_pitch = lerpf(m->look_pitch, armed || rests ? 0 : clampf(st->pitch, -0.7f, 0.6f), ease);
    m->look_yaw = lerpf(m->look_yaw, armed || st->dead ? 0 : h->gaze_yaw * 0.45f, ease);
    h->waited += dt;
    const int posed = rig_step(&h->body, -1, -1, dt, pose || h->fresh || h->snap);
    if (posed) { rig_ground(&h->body, pos, q, 1, h->waited); find_bones(g_assets.models[h->body.v.model].skeleton); arms_pose(h, st, armed, two_hands, h->waited); }
    if (posed) h->fresh = 0;
    /* The coat's bones are the body's and a few more: sent first, they serve everything he wears, and a crowd's fit a frame */
    const int coat = posed && wears(h, WEAR_TORSO, "wear_coat");
    if (coat) { coat_follow(h, &h->worn[WEAR_TORSO], st, pos, q, h->waited); rig_follow(&h->body, &h->body, pos, q, 1, 1); }
    else rig_show(&h->body, pos, q, 1, posed);
    rig_follow(&h->hair, &h->body, pos, q, 1, posed);
    rig_follow(&h->jeans, &h->body, pos, q, 1, posed);
    for (int i = 0; i < WEAR_COUNT; i++) {
        if (!coat || i != WEAR_TORSO) rig_follow(&h->worn[i], &h->body, pos, q, 1, posed);
    }
    if (posed) h->waited = 0;
    h->tip_shown = 0;
    if (!h->held.v.count) return;
    const xform it = mul((xform){ pos, q }, h->held_at);
    const xform at_it = mul(it, h->laden ? h->load.inside : h->inside);
    const float size = h->laden ? h->load.size : h->size;
    const int model = h->held.v.model;
    h->tip = v3_add(at_it.p, v3_mul(quat_rotate(at_it.q, v3(0, gun && h->thing.sight > 0 ? h->thing.sight * 0.6f : 0, g_assets.models[model].bounds_min[2])), size));
    h->tip_shown = 1;
    if (g_assets.models[model].skeleton < 0 || k == HOLD_CARRY || k == HOLD_STICK) { rig_update(&h->held, CLIP_IDLE, 0, 0, at_it.p, at_it.q, size, 1); return; }
    if (!posed) { rig_show(&h->held, at_it.p, at_it.q, size, 0); return; }
    bone_pose local[MAX_BONES_PER_RIG];
    held_pose(&h->thing, model, &(held_state){ .draw = h->draw, .fired = h->fired, .arrow = bow ? h->fetch < 0.3f : !st->empty, .cocked = h->cocked,
        .whirl = h->whirl, .down = quat_rotate(inverse(at_it.q), v3(0, -1, 0)) }, local);
    rig_apply(&h->held, local, at_it.p, at_it.q, size);
}
