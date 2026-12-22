#include "app/human.h"

/* The speeds of the survivor's clips, see chars.rs */
#define WALK_SPEED 1.6f
#define RUN_SPEED 5.0f

vec3 worn_middle(const vis *v, float up) {
    if (!v->count) return v3(0, 0, 0);
    const pak_model *m = &g_assets.models[v->model];
    return v3((m->bounds_min[0] + m->bounds_max[0]) * 0.5f, lerpf(m->bounds_min[1], m->bounds_max[1], up), (m->bounds_min[2] + m->bounds_max[2]) * 0.5f);
}

vec3 in_hand(const vis *held, vec3 grip, quat q, const item_def *d, float scale) {
    return d && d->kind == ITEM_WEARABLE ? v3_sub(grip, v3_mul(quat_rotate(q, worn_middle(held, 0.5f)), scale)) : grip;
}

void human_free(human *h) {
    if (!h->shown) return;
    rig_free(&h->body);
    for (int i = 0; i < WEAR_COUNT; i++) rig_free(&h->worn[i]);
    vis_free(&h->held);
    h->shown = 0;
}

static void dress(human *h, const content *c, const human_state *st) {
    if (h->held_item != st->held) {
        vis_free(&h->held);
        h->held_item = st->held;
        if (st->held != NONE16) h->held = vis_create_content(c->items[st->held].model, st->pos, 0, 1, TINT_DEFAULT);
    }
    for (int i = 0; i < WEAR_COUNT; i++) {
        const u16 w = st->worn[i];
        if (w == h->worn_item[i]) continue;
        rig_free(&h->worn[i]);
        h->worn_item[i] = w;
        if (w != NONE16 && g_assets.model_of[c->items[w].model] != NONE16) rig_create(&h->worn[i], g_assets.model_of[c->items[w].model], TINT_DEFAULT);
    }
}

static int upright_bow(const human *h, const item_def *d) {
    if (!d || d->attack != ATTACK_BOW) return 0;
    const pak_model *m = &g_assets.models[h->held.model];
    return m->bounds_max[1] - m->bounds_min[1] > 0.8f;      /* crossbows are held like guns */
}

/* Rifles are carried in both hands, muzzle down */
static int two_handed(const human *h, const item_def *d) {
    if (!d || !h->held.count || (d->attack != ATTACK_GUN && d->attack != ATTACK_BEAM && d->attack != ATTACK_BOW) || upright_bow(h, d)) return 0;
    const pak_model *m = &g_assets.models[h->held.model];
    return m->bounds_max[2] - m->bounds_min[2] > 0.6f;
}

static int clip_of(const human_state *st, const item_def *d, int carry) {
    if (st->dead) return CLIP_DIE;
    if (st->airborne) return CLIP_JUMP;
    if (st->swinging && d && d->attack != ATTACK_GUN) return CLIP_SWING;
    return st->shooting ? CLIP_SHOOT : st->aiming || carry ? CLIP_AIM : CLIP_IDLE;
}

void human_show(human *h, const content *c, const human_state *st, float dt, int pose) {
    if (!h->shown) {
        *h = (human){ .shown = 1, .held_item = NONE16 };
        for (int i = 0; i < WEAR_COUNT; i++) { h->worn[i].slot = -1; h->worn_item[i] = NONE16; }
        rig_create(&h->body, assets_model("char_survivor"), TINT_DEFAULT);
        h->ease.hp = st->hp;
    }
    dress(h, c, st);
    const item_def *d = st->held == NONE16 ? 0 : &c->items[st->held];
    rig_motion *m = &h->body.motion;
    m->walk = WALK_SPEED;
    m->run = RUN_SPEED;
    gait_follow(m, &h->ease, st->dead ? v3(0, 0, 0) : st->vel, st->yaw, st->dead ? 0 : st->hp, dt);
    const int armed = st->aiming || st->shooting, carry = two_handed(h, d) && !st->dead;
    const float ease = 1 - expf(-dt * 12);
    m->crouch = lerpf(m->crouch, st->crouching && !st->dead, ease);
    m->arms = lerpf(m->arms, carry && !armed ? -0.6f : 0, ease);
    m->off_arm = lerpf(m->off_arm, armed && !carry && !upright_bow(h, d) ? -1.0f : 0, ease);
    m->aim = lerpf(m->aim, armed ? st->pitch : 0, ease);
    m->look_pitch = lerpf(m->look_pitch, armed ? 0 : clampf(st->pitch, -0.7f, 0.6f), ease);
    const quat q = quat_yaw(st->yaw);
    rig_update(&h->body, clip_of(st, d, carry), -1, dt, st->pos, q, 1, pose || h->body.fade == 0);
    for (int i = 0; i < WEAR_COUNT; i++) rig_follow(&h->worn[i], &h->body, st->pos, q, 1);
    vec3 hp; quat hq;
    if (!h->held.count) return;
    /* A bow stands upright in the left hand, the right one is at its string */
    if (upright_bow(h, d) && !rig_bone(&h->body, "grip_l", st->pos, q, 1, &hp, &hq)) {
        vis_move(&h->held, hp, armed ? quat_mul(q, quat_axis(v3(1, 0, 0), st->pitch)) : hq, 1);
        return;
    }
    if (rig_bone(&h->body, "grip_r", st->pos, q, 1, &hp, &hq)) vis_move(&h->held, v3_add(st->pos, v3(0, 1, 0)), q, 1);
    else vis_move(&h->held, in_hand(&h->held, hp, hq, d, 1), hq, 1);
}
