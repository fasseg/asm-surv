#include <stdio.h>
#include "app/hands.h"
#include "app/human.h"

/* Everything happens in camera space at full size: x right, y up, -z ahead. It is drawn shrunk towards
   the eye, which looks the same and keeps the hands out of walls. */
static const float NEAR = 0.5f;

/* --- state --- */
/* A damped spring: x follows its target with some lag and overshoot */
typedef struct spring { float x, v; } spring;
static void pull(spring *s, float to, float stiff, float damp, float dt) {
    for (int i = 0; i < 4; i++) { s->v += ((to - s->x) * stiff - s->v * damp) * dt * 0.25f; s->x += s->v * dt * 0.25f; }
}
static struct {
    rig arms, sleeve, glove, held; vis round;
    int sleeve_model, glove_model;
    int item, want;                                         /* what is shown and what should be */
    thing thing; xform inside; float size;                  /* inside: the model within the grip */
    int skeleton, held_bones;
    float up;                                               /* 0 out of sight, 1 raised */
    int shots;
    float swing, contact, period; int thrown;               /* seconds since the blow began */
    float fired, reload, spoon;                             /* seconds since the last shot; length of the reload; aim 0..1 */
    float aim, run, calm, draw, fetch, busy;
    float pulled, full, whirl, spin;                        /* the string hand; seconds at full draw; the sling as a pendulum */
    spring sway_x, sway_y, roll, recoil, climb, drop, jolt, side;
    float yaw, pitch;
    xform left, right; int settled;
    vec3 tip; int tip_shown;
    bone_pose bind[MAX_BONES_PER_RIG];
    int root, bone_l[5], bone_r[5];                         /* upper arm, lower arm, twist, hand, grip */
    int bare;                                               /* she wears no long sleeves */
} h;

void hands_hide(void) {
    rig_free(&h.arms); rig_free(&h.sleeve); rig_free(&h.glove); rig_free(&h.held); vis_free(&h.round);
    h.item = NONE16; h.up = 0; h.sleeve_model = h.glove_model = -1; h.tip_shown = 0; h.settled = 0;
    h.swing = h.fired = 10;
}
void hands_reset(void) {
    memset(&h, 0, sizeof h);
    h.arms.slot = h.sleeve.slot = h.glove.slot = h.held.slot = -1;
    hands_hide();
}

void hands_event(const sim *s, const sim_event *e) {
    if (e->who != g.me && e->who != NOBODY) return;         /* these are one's own hands: what others do moves theirs */
    switch ((event_kind)e->kind) {
    case EV_SWING:
        h.swing = 0; h.thrown = e->value > 0; h.period = maxf(s->players[g.me].swing, 0.2f);
        h.contact = h.thrown ? 0.07f : minf(h.period * 0.3f, 0.25f);
        break;
    case EV_SHOT: case EV_BEAM:
        if (e->index != NONE32) break;
        h.fired = 0; h.shots = (h.shots + 1) % 6;
        if (h.thing.style == HOLD_BOW) { h.fetch = 1.3f; h.jolt.v -= 0.9f; h.side.v += 30; break; }
        if (h.thing.style == HOLD_THROW) { h.swing = 0; h.thrown = 1; h.period = 0.6f; h.contact = 0.09f; h.spin = 26; break; }
        h.recoil.v += 1.5f * h.thing.kick; h.climb.v += 95 * h.thing.kick;
        h.side.v += 40 * h.thing.kick * sinf(g.time * 57);
        break;
    case EV_RELOAD: h.reload = maxf(e->value, 0.1f); break;
    case EV_HIT_NODE: case EV_HIT_CREATURE: case EV_HIT_PIECE: case EV_HIT_GROUND:
        /* The tool stops dead in what it hits */
        if (fabsf(h.swing - h.contact) < 0.09f && !h.thrown) { h.jolt.v += e->kind == EV_HIT_CREATURE ? 1.0f : 2.2f; h.climb.v += 120; }
        break;
    default: break;
    }
}

int hands_tip(vec3 *out) { *out = h.tip; return h.tip_shown; }

/* --- what is in the hand --- */
static void take(const sim *s, int item) {
    rig_free(&h.held); vis_free(&h.round);
    h.item = item;
    h.thing = (thing){ .style = HOLD_NOTHING };
    h.inside = at(0, 0, 0); h.size = 1;
    if (item == NONE16) return;
    const item_def *d = &s->c->items[item];
    const int model = d->model < MAX_MODELS ? g_assets.model_of[d->model] : NONE16;
    if (model == NONE16) return;
    const int shown = assets_carried(model);
    rig_create(&h.held, shown, TINT_INDOOR);
    h.thing = held_find(shown, &h.inside, &h.size);
    /* A crossbow's next bolt comes in the second hand. Other rounds have no model of a single one */
    if (h.thing.tip.x > 0 && d->ammo != NONE16) h.round = vis_create_content(s->c->items[d->ammo].model, v3(0, -1000, 0), 0, 1, TINT_INDOOR);
}

/* "arms_bare" is what she wears on her arms. Her made body has long sleeves, and then it is one, as long as his; on the old
   body it is skin and ends well before the hand */
static int bare_arms(void) {
    const int hers = assets_model("arms_bare"), his = assets_model("arms_sleeve_shirt");
    return hers >= 0 && his >= 0 && g_assets.models[hers].bounds_max[0] < g_assets.models[his].bounds_max[0] - 0.02f;
}

static void dress(const player *p, const content *c) {
    static const struct { const char *worn, *arms; int hand; } covers[] = { { "wear_coat", "arms_sleeve_coat", 0 }, { "wear_hazmat", "arms_sleeve_hazmat", 0 }, { "wear_exosuit", "arms_sleeve_exo", 0 },
        { "wear_gloves", "arms_gloves", 1 }, { "wear_gauntlets", "arms_gauntlets", 1 } };
    const look_parts l = look_of(p->look);
    static char arms[2][40];                                   /* in the style of the garment, like coat-fur */
    const char *sleeve = l.woman ? "arms_bare" : "arms_sleeve_shirt", *glove = 0;
    for (int i = 0; i < WEAR_COUNT; i++) {
        if (stack_empty(&p->worn[i])) continue;
        const int m = c->items[p->worn[i].item].model;
        if (m >= c->model_count) continue;
        const char *id = c->models[m].id;
        const size_t kind = strcspn(id, "-");
        for (size_t k = 0; k < COUNT(covers); k++) if (!strncmp(id, covers[k].worn, kind) && !covers[k].worn[kind]) {
            const int hand = covers[k].hand;
            snprintf(arms[hand], sizeof arms[hand], "%s%s", covers[k].arms, id + kind);
            *(hand ? &glove : &sleeve) = arms[hand];
        }
    }
    /* That suit has rubber gloves of its own: the leather ones, tinted from its brown to the dark grey of rubber */
    const int rubber = !glove && !strncmp(sleeve, "arms_sleeve_hazmat", 18);
    if (rubber) glove = "arms_gloves";
    const int want = assets_model(sleeve), hand = glove ? assets_model(glove) : -1;
    if (want != h.sleeve_model) { rig_free(&h.sleeve); h.sleeve_model = want; if (want >= 0) rig_create(&h.sleeve, want, TINT_INDOOR); }
    vis_tint(&h.arms.v, look_skin_tint(l));
    const int hers = !strcmp(sleeve, "arms_bare");
    vis_tint(&h.sleeve.v, hers && h.bare ? look_skin_tint(l) : hers || !strcmp(sleeve, "arms_sleeve_shirt") ? look_shirt_tint(l) : TINT_INDOOR);
    if (hand != h.glove_model) { rig_free(&h.glove); h.glove_model = hand; if (hand >= 0) rig_create(&h.glove, hand, TINT_INDOOR); }
    vis_tint(&h.glove.v, rubber ? TINT_INDOOR & 0xff8a54 : TINT_INDOOR);
}

static int prepare(void) {
    if (h.arms.v.count) return 1;
    const int model = assets_model("arms_first_person");
    if (model < 0) return 0;
    rig_create(&h.arms, model, TINT_INDOOR);
    h.skeleton = g_assets.models[model].skeleton;
    if (h.skeleton < 0) return 0;
    pose_sample(h.skeleton, 0, 0, h.bind);
    h.bare = bare_arms();
    static const char *const names[] = { "upper_arm", "lower_arm", "twist", "hand", "grip" };
    for (int i = 0; i < 5; i++) for (int right = 0; right < 2; right++) {
        char name[24];
        snprintf(name, sizeof name, "%s_%c", names[i], right ? 'r' : 'l');
        (right ? h.bone_r : h.bone_l)[i] = maxi(skeleton_bone(h.skeleton, name), 0);
    }
    return 1;
}

/* --- arms --- */
/* The bones of one hand from the pose of a clip */
static void fingers(bone_pose *local, const bone_pose *clip, int right, float t) {
    const int first = (right ? h.bone_r : h.bone_l)[3] + 1, last = (right ? h.bone_r : h.bone_l)[4];
    for (int i = first; i < last; i++) local[i].rot = blend(local[i].rot, clip[i].rot, t);
}

/* Bends an arm so that its hand gets to `hand`, given in camera space. The elbow goes towards `out`, its x away from the body */
static void reach(bone_pose *local, int right, xform hand, vec3 out) {
    const int *b = right ? h.bone_r : h.bone_l;
    const vec3 to_elbow = h.bind[b[1]].pos, to_twist = h.bind[b[2]].pos, to_wrist = v3_add(to_twist, h.bind[b[3]].pos);
    const float side = right ? 1.0f : -1.0f, most = (v3_len(to_elbow) + v3_len(to_wrist)) * 0.985f;
    vec3 shoulder = v3(0.19f * side, -0.27f, 0.10f), elbow, end;
    /* The shoulder comes along when the arm is too short */
    const vec3 way = v3_sub(hand.p, shoulder);
    if (v3_len(way) > most) shoulder = v3_mad(hand.p, v3_norm(way), -most);
    quat q[2];
    limb_bend(to_elbow, to_wrist, shoulder, hand.p, v3(out.x * side, out.y, out.z), &elbow, &end, q);
    /* The forearm takes most of the hand's turn about its axis */
    const vec3 axis = v3_norm(to_wrist);
    const float angle = limb_twist(to_wrist, q[1], hand.q);
    q[1] = quat_mul(q[1], quat_axis(axis, angle * 0.35f));
    const quat half = quat_mul(q[1], quat_axis(axis, angle * 0.42f));
    local[b[0]].pos = shoulder; local[b[0]].rot = q[0];
    local[b[1]].rot = quat_mul(inverse(q[0]), q[1]);
    local[b[2]].rot = quat_mul(inverse(q[1]), half);
    local[b[3]].rot = quat_mul(inverse(half), hand.q);
}

static const bone_pose *hold_clip(const char *name, bone_pose *out) {
    pose_sample(h.skeleton, skeleton_clip(h.skeleton, name), 0, out);
    return out;
}
/* Where the hand is if its grip holds `item` */
static xform hand_on(xform item, const bone_pose *clip, int right) {
    const bone_pose *k = &clip[(right ? h.bone_r : h.bone_l)[4]];
    return mul(item, inv((xform){ k->pos, k->rot }));
}

/* --- motion --- */
static float ease_out(float t) { return 1 - (1 - t) * (1 - t); }
static float ease(float t) { return t * t * (3 - 2 * t); }

/* A hand that goes for new ammunition: 0 at the port, 1 out of sight */
static float trip(float t, float from, float to) {
    const float u = clampf((t - from) / (to - from), 0, 1);
    return u < 0.4f ? ease(u / 0.4f) : u < 0.55f ? 1 : 1 - ease((u - 0.55f) / 0.45f);
}

void hands_frame(const sim *s, const hands_view *v, float dt) {
    if (!prepare()) return;
    const player *p = me();
    const item_stack *stack = &p->bag[p->hotbar];
    const int item = stack_empty(stack) || v->building ? NONE16 : stack->item;
    dt = minf(dt, 0.05f);
    dress(p, s->c);

    /* Lower the old thing, raise the new one */
    if (item != h.item) { h.up -= dt / 0.12f; if (h.up <= 0) { h.up = 0; take(s, item); h.swing = h.fired = 10; h.busy = h.fetch = h.pulled = h.whirl = h.spin = 0; } }
    else h.up = minf(1, h.up + dt / 0.3f);
    const float lower = item == h.item ? 1 - ease_out(h.up) : 1 - h.up;
    const thing *k = &h.thing;
    const int gun = k->style >= HOLD_PISTOL && k->style <= HOLD_HIP, bow = k->style == HOLD_BOW;
    const int crossbow = gun && k->tip.x > 0, sling = k->style == HOLD_THROW && k->model && !strcmp(k->model, "wpn_sling");

    /* Timers */
    h.swing += dt; h.fired += dt;
    h.fetch = maxf(0, h.fetch - dt / 0.55f);
    const float draw = maxf(p->draw, 0);
    h.draw += (draw - h.draw) * minf(1, dt * (draw < h.draw ? 60 : 22));
    if (h.fetch <= 0.7f) h.pulled += (h.draw - h.pulled) * (draw < h.pulled ? 1 - expf(-dt * 7) : 1);     /* after a shot it leaves from where it let go */
    h.full = h.draw > 0.96f ? h.full + dt : 0;
    const int aiming = bow ? draw > 0 || v->zoom > 1.05f || h.fired < 0.45f : sling ? v->zoom > 1.05f && p->reload <= 0 : gun && v->zoom > 1.05f && p->reload <= 0;
    h.aim += ((aiming ? 1.0f : 0.0f) - h.aim) * minf(1, dt * 11);
    const int running = p->sprinting && v->speed > 3.5f && p->reload <= 0 && h.fired > 0.4f && h.swing > h.period && draw <= 0;
    h.run += ((running ? 1.0f : 0.0f) - h.run) * minf(1, dt * 7);
    const float steady = 1 - 0.8f * h.aim;
    for (int i = 0; i < 4 && sling; i++) {
        if (aiming) h.spin += (13 - h.spin) * dt * 0.8f;
        h.spin -= (sinf(h.whirl) * 23 + h.spin * (aiming ? 0.3f : 3)) * dt * 0.25f;
        h.whirl += h.spin * dt * 0.25f;
    }

    /* Springs: the hands lag behind the view and swing past it */
    float dyaw = h.yaw - g.yaw; const float dpitch = h.pitch - g.pitch;
    if (dyaw > PI_F) dyaw -= 2 * PI_F; else if (dyaw < -PI_F) dyaw += 2 * PI_F;
    if (!h.settled) dyaw = 0;
    h.yaw = g.yaw; h.pitch = g.pitch;
    const float rate = 1 / maxf(dt, 0.004f);
    pull(&h.sway_x, clampf(dyaw * rate * 1.6f, -9, 9), 90, 13, dt);
    pull(&h.sway_y, clampf((h.settled ? dpitch : 0) * rate * 1.6f, -8, 8), 90, 13, dt);
    pull(&h.roll, clampf(dyaw * rate * 1.8f, -8, 8), 60, 10, dt);
    pull(&h.recoil, 0, 190, 21, dt); pull(&h.climb, 0, 150, 17, dt); pull(&h.side, 0, 150, 17, dt);
    pull(&h.jolt, 0, 260, 19, dt);
    pull(&h.drop, v->dip + clampf(-p->body.vel.y * 0.006f, -0.035f, 0.05f) * (p->body.grounded ? 0.0f : 1.0f), 120, 13, dt);

    /* The item's place, piece by piece */
    place now = add_place(styles[k->style].rest, k->rest, 1);
    now = add_place(now, styles[k->style].run, ease(h.run));
    const float over = maxf(h.period, h.contact + 0.35f);
    now = add_place(now, styles[k->style].aside, 1 - smoothf(0, 0.1f, h.swing) * smoothf(over, over - 0.3f, h.swing));
    place aimed = { { 0, k->sight > 0 ? -k->sight : -0.15f, k->out > 0 ? -k->out : k->style == HOLD_PISTOL ? -0.46f : -0.29f }, { 0, 0, 0 } };
    if (k->above > 0) { aimed.p.y -= k->above; aimed.r.x = atan2f(k->above, k->front) * 180 / PI_F; }
    if (bow) aimed = (place){ { 0.045f, -0.105f, -0.60f }, { 5, 8, 12 } };     /* the hand at the string goes past the cheek */
    if (sling) aimed = (place){ { 0.25f, 0.0f, -0.44f }, { 18, 4, -8 } };
    now = mix_place(now, aimed, ease(clampf(h.aim, 0, 1)));
    now = add_place(now, held_blow(k->style, h.swing, h.contact, h.period, h.thrown), 1);
    if (k->style == HOLD_THROW) now = add_place(now, styles[k->style].back, ease(h.draw));
    /* What is thrown has left the hand, which opens and gets the next one from below */
    const float since = h.thrown && !sling ? h.swing - h.contact : -1;
    const float let_go = since > 0 ? smoothf(0, 0.05f, since) * smoothf(0.42f, 0.3f, since) : 0;
    const int left_it = since > 0 && since < 0.3f;
    now.p.y -= 0.3f * smoothf(0.1f, 0.26f, since) * smoothf(0.52f, 0.34f, since);
    if (k->style == HOLD_POWER && h.swing < h.period + 0.1f) { now.p.x += sinf(g.time * 190) * 0.0016f; now.p.y += sinf(g.time * 233) * 0.0016f; }
    if (bow) {
        /* A full draw tires the arms; after the shot the bow tips forward and comes back */
        const float tired = h.full > 0 ? 0.15f + held_tremble(h.full) : 0, tip = smoothf(0, 0.09f, h.fired) * smoothf(0.6f, 0.16f, h.fired);
        now.p.x += (sinf(g.time * 21) + sinf(g.time * 34)) * 0.0011f * tired; now.p.y += (sinf(g.time * 27) + sinf(g.time * 5)) * 0.0011f * tired;
        now.r.z += sinf(g.time * 24) * 0.25f * tired;
        now.r.x -= 9 * tip; now.p.y -= 0.012f * tip;
    }

    /* Walking swings in an eight, breathing never stops */
    const float w = v->bob * lerpf(1, 1.7f, h.run) * steady, ph = v->bob_phase;
    now.p.x += sinf(ph * 0.5f - 0.5f) * 0.0125f * w; now.p.y += (sinf(ph - 0.9f) - 0.4f) * 0.0085f * w;
    now.r.z += sinf(ph * 0.5f - 0.8f) * 1.5f * w; now.r.x += sinf(ph - 1.3f) * 0.9f * w; now.r.y += sinf(ph * 0.5f - 1) * 1.1f * w;
    const float breath = sinf(g.time * 1.55f) * steady;
    now.p.y += breath * 0.0022f; now.r.x += sinf(g.time * 1.55f - 0.7f) * 0.35f * steady;

    now.p.x += h.sway_x.x * 0.0042f * steady; now.p.y -= h.sway_y.x * 0.0036f * steady;
    now.r.y += h.sway_x.x * 0.55f * steady; now.r.x += h.sway_y.x * 0.5f * steady; now.r.z += h.roll.x * 0.55f * steady;
    now.p.z += h.recoil.x * lerpf(1, 0.75f, h.aim) + h.jolt.x * 0.5f; now.p.y += h.recoil.x * 0.12f;
    now.r.x += h.climb.x * lerpf(1, 0.45f, h.aim); now.r.y += h.side.x * 0.35f;
    now.p.y -= h.drop.x * 0.75f; now.r.x -= h.drop.x * 30;
    now.p.y -= lower * 0.34f; now.p.z += lower * 0.08f; now.r.x -= lower * 34; now.r.z += lower * 12;
    if (p->life.sleeping || v->hidden) now.p.y -= 1;

    /* Reloading: the weapon tips over, the second hand does the work */
    const float r = p->reload > 0 && h.reload > 0 ? clampf(1 - p->reload / h.reload, 0, 1) : 1;
    const float tipped = smoothf(0, 0.13f, r) * smoothf(1, 0.88f, r);
    float away = 0, bolt = 0, cocked = stack->charge > 0;                                /* the hand's trip; the bolt's way */
    vec3 mag = { 0, 0, 0 };
    int at_port = 0;
    xform round = at(0, -1000, 0);
    if (r < 1) {
        now = add_place(now, (place){ { -0.05f, 0.045f, 0.03f }, { 13, 14, k->reload == RELOAD_ROUNDS ? 32.0f : -24.0f } }, tipped);
        if (k->reload == RELOAD_MAGAZINE) {
            away = trip(r, 0.14f, 0.62f);
            at_port = r > 0.05f && r < 0.68f;
            now.r.x += 4 * smoothf(0.6f, 0.63f, r) * smoothf(0.72f, 0.63f, r);   /* the slap that seats it */
            bolt = smoothf(0.74f, 0.8f, r) * smoothf(0.86f, 0.84f, r);
        } else if (k->reload == RELOAD_ROUNDS) {
            const float n = 4, u = clampf((r - 0.1f) / 0.72f, 0, 0.9999f) * n;
            away = r > 0.1f && r < 0.82f ? 0.55f * trip(u - floorf(u), 0.05f, 0.95f) : 0;
            at_port = r > 0.04f && r < 0.84f;
            bolt = smoothf(0.02f, 0.08f, r) * smoothf(0.94f, 0.88f, r);
        } else if (crossbow) {                                 /* the string first, then a bolt */
            cocked = maxf(cocked, smoothf(0.14f, 0.40f, r));
            away = trip(r, 0.42f, 0.82f);
            now.r.x += 5 * smoothf(0.12f, 0.2f, r) * smoothf(0.44f, 0.38f, r); now.p.z -= 0.03f * smoothf(0.12f, 0.3f, r) * smoothf(0.44f, 0.38f, r);
        } else { away = trip(r, 0.1f, 0.7f); at_port = r > 0.05f && r < 0.8f; bolt = smoothf(0.05f, 0.12f, r) * smoothf(0.88f, 0.8f, r); }
        mag = v3_mul(v3(-0.05f, -1, 0.25f), 0.34f * away);
    }
    /* Guns worked by hand are cycled after the shot */
    if (k->travel > 0 && r >= 1) {
        const int slow = k->kick > 1.55f;
        const float t = slow ? (h.fired - 0.22f) / 0.42f : h.fired / 0.07f;
        if (t > 0 && t < 1) { bolt = sinf(t * PI_F); if (slow) now = add_place(now, (place){ { 0, -0.01f, 0.02f }, { 3, 2, -7 } }, bolt); }
    }

    xform it = place_frame(now);
    it.q = quat_mul(it.q, degrees(0, k->turn, 0));
    bone_pose pose[MAX_BONES_PER_RIG], a[MAX_BONES_PER_RIG], b[MAX_BONES_PER_RIG];
    memcpy(pose, h.bind, sizeof pose);

    /* Hands: the bow is held by the left one */
    const char *main_clip = k->right ? k->right : styles[k->style].right;
    xform left = at(-0.24f, -0.52f, -0.22f), right;
    left.q = degrees(20, -20, 0);
    hold_clip(main_clip, a);
    fingers(pose, hold_clip("grip_open", b), 0, 1);
    fingers(pose, a, !bow, 1);
    if (bow) {
        left = hand_on(it, a, 0);
        /* The other one pulls the string, lets go and gets the next arrow */
        const float open = smoothf(0, 0.05f, h.fired) * smoothf(0.35f, 0.9f, h.fetch);
        const xform string = mul(it, at(k->left_at.x, k->left_at.y, k->left_at.z + DRAW_LENGTH * h.pulled + 0.03f * open));
        hold_clip(k->left, b);
        fingers(pose, b, 1, 1);
        if (open > 0) { bone_pose o[MAX_BONES_PER_RIG]; fingers(pose, hold_clip("grip_open", o), 1, open * 0.35f); }
        right = hand_on(string, b, 1);
        xform quiver = at(0.34f, -0.5f, 0.0f); quiver.q = right.q;
        /* Down and back from beside the cheek, never forward past the eye */
        right = mix(right, quiver, smoothf(1.3f, 0.95f, h.fetch) * smoothf(0, 0.45f, h.fetch));
        /* It comes to the string to draw: with the bow at rest the arm would cross the picture */
        right = mix(quiver, right, ease(clampf(h.aim * 1.6f, 0, 1)));
    } else {
        right = hand_on(it, a, 1);
        right.p.y -= k->low * ease(clampf(h.aim, 0, 1));
        if (let_go > 0) { bone_pose o[MAX_BONES_PER_RIG]; fingers(pose, hold_clip("grip_open", o), 1, let_go); }
        if (k->left) {
            hold_clip(k->left, b);
            fingers(pose, b, 0, 1);
            xform spot = { k->left_at, degrees(k->left_turn.x, k->left_turn.y, k->left_turn.z) };
            /* From behind the eye that arm would cross the picture: here it has the end of the haft */
            if (k->style == HOLD_HEAVY) spot.p.z = 0.18f;
            const xform hold = hand_on(mul(it, spot), b, 0);
            left = hold;
            left.p.y -= 0.4f * k->low * ease(clampf(h.aim, 0, 1));
        }
        if (r < 1) {                                           /* to the port and back */
            const int slowly = k->reload == RELOAD_ROUNDS || crossbow;
            hold_clip(crossbow && r < 0.46f ? "grip_string" : slowly ? "grip_carry_10" : "grip_wide", b);
            const float to = smoothf(0.03f, 0.13f, r) * smoothf(slowly ? 0.95f : 0.78f, slowly ? 0.85f : 0.68f, r);
            xform port = { v3_add(k->port, mag), crossbow ? degrees(0, 0, 80) : degrees(-60, 0, 0) };
            if (crossbow) port = mix((xform){ v3(0, k->nock.y + 0.012f, lerpf(k->tip.z - 0.03f, k->nock.z, cocked)), degrees(0, 0, 90) }, port, smoothf(0.42f, 0.55f, r));
            const xform hold = hand_on(mul(it, port), b, 0);
            left = mix(left, hold, to);
            fingers(pose, b, 0, to);
            if (crossbow && r > 0.6f && r < 0.8f) round = (xform){ mul(it, port).p, it.q };
        }
        if (k->style == HOLD_NOTHING && h.swing < h.period) fingers(pose, a, 0, 1);
    }
    /* A second hand that comes or goes does so quickly but not at once */
    if (h.settled) { const float t = minf(1, dt * 26); if (v3_dist(left.p, h.left.p) > 0.10f) left = mix(h.left, left, t); }
    h.left = left; h.right = right; h.settled = 1;
    const vec3 elbow = { 0.55f, -1, 0.25f };
    reach(pose, 0, left, elbow);
    /* A stock lies below the eye: the elbow behind it goes down, out of the picture */
    reach(pose, 1, right, k->out > 0 ? v3_lerp(elbow, v3(0.1f, -1, 0.1f), h.aim) : elbow);

    /* Into the world */
    const quat view = quat_mul(quat_yaw(g.eye_yaw), quat_axis(v3(1, 0, 0), g.eye_pitch));
    /* Culling goes by the bounds of the rest pose, so that has to lie in front of the eye */
    const pak_model *am = &g_assets.models[h.arms.v.model];
    const vec3 off = v3(0, -0.2f - (am->bounds_min[1] + am->bounds_max[1]) * 0.5f, -0.5f - (am->bounds_min[2] + am->bounds_max[2]) * 0.5f);
    pose[h.bone_l[0]].pos = v3_sub(pose[h.bone_l[0]].pos, off); pose[h.bone_r[0]].pos = v3_sub(pose[h.bone_r[0]].pos, off);
    const vec3 from = v3_add(g.eye, v3_mul(quat_rotate(view, off), NEAR));
    rig_apply(&h.arms, pose, from, view, NEAR);
    rig_follow(&h.sleeve, &h.arms, from, view, NEAR, 1);
    rig_follow(&h.glove, &h.arms, from, view, NEAR, 1);
    vis_move(&h.round, round.p.y < -100 ? round.p : v3_add(g.eye, v3_mul(quat_rotate(view, round.p), NEAR)), quat_mul(view, round.q), NEAR);
    h.tip_shown = 0;
    if (!h.held.v.count) return;
    if (left_it) { rig_update(&h.held, CLIP_IDLE, 0, 0, v3(0, -1000, 0), view, 1, 1); return; }
    const xform body = mul(it, h.inside);
    const vec3 pos = v3_add(g.eye, v3_mul(quat_rotate(view, body.p), NEAR));
    const quat q = quat_mul(view, body.q);
    const pak_model *m = &g_assets.models[h.held.v.model];
    if (m->skeleton >= 0 && k->style != HOLD_CARRY && k->style != HOLD_STICK) {
        const u16 ammo = s->c->items[h.item].ammo;                               /* what is still shown, the slot may be empty by now */
        held_state st = { .draw = h.draw, .fired = h.fired, .arrow = 1, .cocked = cocked, .mag = mag, .no_mag = at_port && away > 0.93f, .bolt = bolt, .whirl = h.whirl };
        if (bow) st.arrow = h.fetch < 0.3f && ammo != NONE16 && slots_count(p->bag, BAG_SLOTS, ammo);
        else if (crossbow || sling) st.arrow = stack->charge > 0 || (r < 1 && r > 0.8f);
        st.drum = (h.shots + ease(clampf(h.fired / 0.12f, 0, 1)) + (r < 1 ? 6 * r : 0)) * PI_F / 3;      /* one chamber a shot */
        st.down = quat_rotate(inverse(q), v3(0, -1, 0));
        bone_pose local[MAX_BONES_PER_RIG];
        held_pose(k, h.held.v.model, &st, local);
        rig_apply(&h.held, local, pos, q, NEAR * h.size);
    } else rig_update(&h.held, CLIP_IDLE, 0, 0, pos, q, NEAR * h.size, 1);
    const vec3 tip = v3(0, gun && k->sight > 0 ? k->sight * 0.6f : 0, m->bounds_min[2]);
    h.tip = v3_add(pos, v3_mul(quat_rotate(q, tip), NEAR * h.size));
    h.tip_shown = 1;
}
