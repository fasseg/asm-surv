/* The door that every held input and every command comes through. What a client sends is a wish: here it is measured
 * against what the host itself knows, before any module acts on it. A number from outside is never used unchecked.
 * Two kinds of failure are told apart for whoever judges players (server/guard): what no correct client could ever send,
 * and what happens to honest people through delay. Anything that names a piece or device by its number belongs to the
 * second kind however far away it is: numbers are used again, and the wall somebody aimed at may be another's by now.
 * The modules keep their own rules (reach, cost, knowledge); this only adds what they could not know or never asked. */
#include "sim/sim.h"

#define FAR_SLACK 10.0f            /* a place to build at this much beyond reach is no delay any more */
#define SIGHT_SLACK 1.0f           /* what hides must be this far short of a point: the points tried are about that far apart */
#define HIDES (BODY_BIT(BODY_TERRAIN) | BODY_BIT(BODY_PROP) | BODY_BIT(BODY_PIECE))

/* Repairs in place and tells whether anything was wrong. clampf() lets NaN through (every comparison with it fails),
 * so numbers are asked first. A diagonal from the keys, (1, 1), is no fault: it is shortened as the walk itself does it. */
int sim_input_clean(sim_input *in) {
    int bad = 0;
    float *const number[4] = { &in->move_x, &in->move_z, &in->yaw, &in->pitch };
    for (int i = 0; i < 4; i++) if (!isfinite(*number[i])) { *number[i] = 0; bad = 1; }
    if (fabsf(in->move_x) > 1) { in->move_x = clampf(in->move_x, -1, 1); bad = 1; }
    if (fabsf(in->move_z) > 1) { in->move_z = clampf(in->move_z, -1, 1); bad = 1; }
    const float length = sqrtf(in->move_x * in->move_x + in->move_z * in->move_z);
    if (length > 1) { const float k = 1 / length; in->move_x *= k; in->move_z *= k; }
    if (fabsf(in->yaw) > 7) { in->yaw = remainderf(in->yaw, 2 * PI_F); bad = 1; }           /* clients keep it within a turn */
    if (fabsf(in->pitch) > 1.5708f) { in->pitch = clampf(in->pitch, -1.55f, 1.55f); bad = 1; }
    u8 *const flag[5] = { &in->jump, &in->sprint, &in->crouch, &in->attack, &in->aim };
    for (int i = 0; i < 5; i++) if (*flag[i] > 1) { *flag[i] = 1; bad = 1; }
    return bad;
}

/* Is the way from the eye to the point free of ground, ruins and walls? `ignore` is the body of what is looked at. */
static int line(const sim *s, vec3 eye, vec3 to, u32 ignore) {
    const vec3 d = v3_sub(to, eye);
    const float l = v3_len(d);
    ray_hit h;
    return l <= SIGHT_SLACK + 0.05f || !phys_raycast(s->phys, eye, v3_mul(d, 1 / l), l - SIGHT_SLACK, HIDES, ignore, &h);
}

/* Does that player see anything within `radius` of the point? Nobody tells the server where a client aimed, only what
 * came of it. A net of points around the middle is tried (26 directions, two shells) and one free line is enough.
 * At most 53 rays, and only for what fails. */
static int seen(const sim *s, u32 who, vec3 at, float radius) {
    const vec3 eye = player_eye(s, who);
    if (line(s, eye, at, PHYS_NONE)) return 1;
    for (int shell = 1; shell <= 2; shell++)
        for (int k = 0; k < 27; k++) {
            const vec3 d = v3((float)(k % 3 - 1), (float)(k / 3 % 3 - 1), (float)(k / 9 - 1));
            if (k != 13 && line(s, eye, v3_mad(at, v3_norm(d), radius * 0.5f * (float)shell), PHYS_NONE)) return 1;
        }
    return 0;
}

/* A place to build at. A ghost snaps to a socket whose foot or middle is at most 1.9 m (socket_add in build.c) from
 * the line of the eye, which ends at what the eye rests on: so a correct client can build that far behind what it
 * sees, and no check can be stricter than that. This stops building through walls from a distance, not just behind
 * the nearest corner. */
static int place_seen(const sim *s, u32 who, int def, vec3 pos) {
    return s->players[who].cheats.noclip || seen(s, who, pos, 1.9f) || seen(s, who, build_center(s, def, pos), 1.9f);
}

/* Does the eye meet the thing itself? A correct client had it under the crosshair, so some line from the eye ends on
 * one of its boxes with nothing in between. Their middles, sides and corners are tried: at most 15 rays for each of
 * BOXES_TRIED boxes, spread over the body where it has more (a roof is ten steps and shows the low ones from one
 * side, the high ones from the other). A sliver seen between two walls can be missed; that is why this counts as "late". */
enum { BOXES_TRIED = 4 };
static int body_seen(const sim *s, u32 who, u32 body) {
    const phys_body *const b = phys_get(s->phys, body);
    if (!b || !b->box_count) return 0;
    const vec3 eye = player_eye(s, who);
    const int tried = mini(b->box_count, BOXES_TRIED);
    for (int j = 0; j < tried; j++)
        for (int i = 0; i < 15; i++) {
            const int k = tried > 1 ? j * (b->box_count - 1) / (tried - 1) : 0;
            /* 0: the middle. 1..6: the sides. 7..14: the corners, a little inside */
            vec3 o = v3(0, 0, 0);
            if (i >= 7) o = v3((i - 7) & 1 ? 0.9f : -0.9f, (i - 7) & 2 ? 0.9f : -0.9f, (i - 7) & 4 ? 0.9f : -0.9f);
            else if (i) (&o.x)[(i - 1) / 2] = (i - 1) & 1 ? 1 : -1;
            const box *const x = &b->boxes[k];
            const vec3 local = v3((x->center.x + x->half.x * o.x) * b->scale, (x->center.y + x->half.y * o.y) * b->scale, (x->center.z + x->half.z * o.z) * b->scale);
            const vec3 d = v3_sub(v3_add(b->pos, yaw_rotate(local, b->yaw)), eye);
            const float l = v3_len(d);
            ray_hit h;
            if (l < 0.3f || !phys_raycast(s->phys, eye, v3_mul(d, 1 / l), l + 0.05f, HIDES, PHYS_NONE, &h) || h.body == body) return 1;
        }
    return 0;
}

static refusal_reason piece_check(const sim *s, u32 who, u32 index) {
    const player *const p = &s->players[who];
    if (index >= MAX_PIECES) return REFUSE_INDEX;
    if (index >= (u32)s->piece_top || !s->pieces[index].used || s->pieces[index].def >= s->c->piece_count) return REFUSE_GONE;
    if (!(piece_reach(s, who, index) < PIECE_REACH)) return REFUSE_REACH;
    /* What the server itself found under this player's crosshair needs no second look: the usual case, and exact */
    if ((p->target.kind == BODY_PIECE && p->target.index == index) || p->cheats.noclip) return REFUSE_NONE;
    return body_seen(s, who, s->pieces[index].body) ? REFUSE_NONE : REFUSE_SIGHT;
}

/* Somebody else's. Trying a handle is what honest people do: a door, a crate, a station with another's work in it are
 * "locked" and never held against anybody. Taking apart, rewiring or locking what is another's is different: a correct
 * client offers no such choice (it asks sim_may as this does), unless the rights moved in the last seconds. */
static refusal_reason use_check(const sim *s, u32 who, u32 index) {
    const piece *const q = &s->pieces[index];
    if (!s->rules.online || s->c->pieces[q->def].shape == SHAPE_DOORWAY) return REFUSE_NONE;     /* the frame stands for its door: build.c asks that */
    return (q->device < MAX_DEVICES ? sim_may_open(s, who, q->device) : sim_may(s, who, index, RIGHT_USE)) ? REFUSE_NONE : REFUSE_LOCKED;
}
static refusal_reason right_check(const sim *s, u32 who, u32 index, right_kind what) {
    if (sim_may(s, who, index, what)) return REFUSE_NONE;
    return sim_rights_fresh(s, who, index) ? REFUSE_LOCKED : REFUSE_NOT_YOURS;
}
static refusal_reason piece_right(const sim *s, u32 who, u32 index, right_kind what) {
    const refusal_reason why = piece_check(s, who, index);
    return why ? why : what == RIGHT_USE ? use_check(s, who, index) : right_check(s, who, index, what);
}

/* A device is at hand when its player has it open (it was reached for that, and closes by itself when they walk off),
 * or when they could touch it now. */
static refusal_reason device_check(const sim *s, u32 who, u32 dev) {
    if (dev >= MAX_DEVICES) return REFUSE_INDEX;
    if (!s->devices[dev].used) return REFUSE_GONE;
    if (s->players[who].open_device == dev) return REFUSE_NONE;
    return piece_check(s, who, s->devices[dev].piece);
}

static refusal_reason device_right(const sim *s, u32 who, u32 dev, right_kind what) {
    const refusal_reason why = device_check(s, who, dev);
    return why ? why : what == RIGHT_USE ? use_check(s, who, s->devices[dev].piece) : right_check(s, who, s->devices[dev].piece, what);
}

/* The station of a crafting order: none (by hand), or a device at hand that they may use. To queue more takes the
 * right itself: whoever lost it fetches what is theirs and no more. */
static refusal_reason station_check(const sim *s, u32 who, u32 dev, int more) {
    if (dev == NONE32) return REFUSE_NONE;
    const refusal_reason why = device_right(s, who, dev, RIGHT_USE);
    return why || !more || sim_may(s, who, s->devices[dev].piece, RIGHT_USE) ? why : REFUSE_LOCKED;
}

/* 0..: bag, 100..: worn, 200..: the container this player has open. The server may have shut it a moment ago. */
static refusal_reason slot_check(const sim *s, u32 who, u32 slot) {
    const player *const p = &s->players[who];
    if (slot < BAG_SLOTS || (slot >= 100 && slot < 100 + WEAR_COUNT)) return REFUSE_NONE;
    if (slot < 200 || slot >= 200 + CONTAINER_SLOTS) return REFUSE_INDEX;
    if (p->open_container >= MAX_CONTAINERS || !s->containers[p->open_container].used) return REFUSE_NOT_OPEN;
    /* Locked in this very tick, before the panel shut in front of them */
    const u32 dev = p->open_device;
    if (s->rules.online && dev < MAX_DEVICES && s->devices[dev].used && s->devices[dev].container == p->open_container && !sim_may_open(s, who, dev)) return REFUSE_LOCKED;
    return slot - 200 < s->containers[p->open_container].slots ? REFUSE_NONE : REFUSE_NOT_OPEN;
}

/* May change the command where a value only needs tidying. The caller made sure that cmd->who is in the game. */
refusal_reason sim_cmd_check(const sim *s, sim_cmd *cmd) {
    const u32 who = cmd->who;
    const player *const p = &s->players[who];
    refusal_reason why = REFUSE_NONE;
    if (cmd->kind == CMD_NONE || cmd->kind >= CMD_COUNT) return REFUSE_VALUE;
    if (!isfinite(cmd->pos.x) || !isfinite(cmd->pos.y) || !isfinite(cmd->pos.z) || !isfinite(cmd->yaw)) return REFUSE_VALUE;
    if (p->life.dead) return cmd->kind == CMD_RESPAWN ? REFUSE_NONE : REFUSE_DEAD;
    switch ((cmd_kind)cmd->kind) {
    case CMD_MOVE_STACK:
        if (cmd->n > 0xffff) return REFUSE_VALUE;
        if ((why = slot_check(s, who, cmd->a))) return why;
        return slot_check(s, who, cmd->b);
    case CMD_DROP_STACK:
        if (cmd->n > 0xffff) return REFUSE_VALUE;
        return slot_check(s, who, cmd->a);
    case CMD_USE_ITEM: case CMD_QUICK_MOVE: case CMD_REPAIR: case CMD_DISMANTLE: return slot_check(s, who, cmd->a);
    case CMD_SELECT_HOTBAR: return cmd->a < HOTBAR ? REFUSE_NONE : REFUSE_INDEX;
    case CMD_ATTACH_PART:
        if ((why = slot_check(s, who, cmd->a))) return why;
        return slot_check(s, who, cmd->b);
    case CMD_DETACH_PART: return cmd->b < STACK_PARTS ? slot_check(s, who, cmd->a) : REFUSE_INDEX;
    case CMD_CRAFT:
        if (cmd->a >= (u32)s->c->recipe_count) return REFUSE_INDEX;
        if (cmd->n < 1 || cmd->n > MAX_BATCH) return REFUSE_VALUE;
        for (int i = 0; i < 6; i++) {
            const u16 wish = cmd->slots[i];                   /* nothing, a slot of the bag, or a kind of thing there is */
            if (wish == NONE16 || wish < BAG_SLOTS) continue;
            const int item = (wish - BAG_SLOTS) / (MAX_MATERIALS + 1), material = (wish - BAG_SLOTS) % (MAX_MATERIALS + 1);
            if (!stock_wished(wish) || item >= s->c->item_count || (material != MAX_MATERIALS && material >= s->c->material_count)) return REFUSE_INDEX;
        }
        return station_check(s, who, cmd->b, 1);
    case CMD_CRAFT_CANCEL: return cmd->a < QUEUE_LEN ? station_check(s, who, cmd->b, 0) : REFUSE_INDEX;
    case CMD_RESEARCH: return cmd->a < (u32)s->c->research_count ? REFUSE_NONE : REFUSE_INDEX;
    case CMD_BUILD: {
        if (cmd->a >= (u32)s->c->piece_count) return REFUSE_INDEX;
        if (fabsf(cmd->pos.x) > WORLD_HALF || fabsf(cmd->pos.z) > WORLD_HALF || fabsf(cmd->pos.y) > 2000 || fabsf(cmd->yaw) > 64) return REFUSE_VALUE;
        const float far = build_reach(s, who, (int)cmd->a, cmd->pos);
        if (far > BUILD_REACH) return far > BUILD_REACH + FAR_SLACK ? REFUSE_REACH_FAR : REFUSE_REACH;
        return place_seen(s, who, (int)cmd->a, cmd->pos) ? REFUSE_NONE : REFUSE_SIGHT;
    }
    case CMD_REPAIR_PIECE: return piece_check(s, who, cmd->a);                  /* mending is for everybody */
    case CMD_USE_PIECE: return piece_right(s, who, cmd->a, RIGHT_USE);
    case CMD_UPGRADE_PIECE: case CMD_REMOVE_PIECE: return piece_right(s, who, cmd->a, RIGHT_CHANGE);
    case CMD_LOCK:
        if (!s->rules.online) return REFUSE_VALUE;
        return cmd->b < LOCK_KINDS ? piece_right(s, who, cmd->a, RIGHT_LOCK) : REFUSE_INDEX;
    case CMD_TOGGLE_DEVICE: return device_right(s, who, cmd->a, RIGHT_USE);
    case CMD_UNLINK: return device_right(s, who, cmd->a, RIGHT_CHANGE);
    case CMD_SET_FILTER:
        if (cmd->b != NONE16 && cmd->b >= (u32)s->c->item_count) return REFUSE_INDEX;
        return device_right(s, who, cmd->a, RIGHT_CHANGE);
    case CMD_LINK: {                             /* the first was picked a while ago, the second is under the crosshair now */
        if (cmd->n > LINK_ITEM) return REFUSE_INDEX;
        const refusal_reason first = device_check(s, who, cmd->a), second = device_check(s, who, cmd->b);
        if (first == REFUSE_INDEX || second == REFUSE_INDEX) return REFUSE_INDEX;
        if (first == REFUSE_GONE || second == REFUSE_GONE) return REFUSE_GONE;
        if (first && second) return second;
        /* Both ends: nobody runs a cable from their generator into a stranger's machine or the other way */
        const refusal_reason a = right_check(s, who, s->devices[cmd->a].piece, RIGHT_CHANGE), b = right_check(s, who, s->devices[cmd->b].piece, RIGHT_CHANGE);
        return a == REFUSE_NOT_YOURS || b == REFUSE_NOT_YOURS ? REFUSE_NOT_YOURS : a ? a : b;
    }
    case CMD_INTERACT:                           /* whatever the server found under their crosshair */
        return p->target.kind == BODY_PIECE && !target_far(&p->target) && p->target.index < (u32)s->piece_top && s->pieces[p->target.index].used ? use_check(s, who, p->target.index) : REFUSE_NONE;
    case CMD_CREW:                               /* who may do what in a crew is crew business (people.c): nothing there is evidence */
        if (!s->rules.online) return REFUSE_VALUE;
        if (cmd->a >= CREW_ACTS) return REFUSE_INDEX;
        if (cmd->a != CREW_INVITE && cmd->a != CREW_REMOVE && cmd->a != CREW_HAND_OVER) return REFUSE_NONE;
        return cmd->b >= MAX_PEOPLE ? REFUSE_INDEX : s->people[cmd->b].used ? REFUSE_NONE : REFUSE_GONE;
    case CMD_UNSTUCK: return s->rules.online ? REFUSE_NONE : REFUSE_VALUE;
    case CMD_EMOTE: return cmd->a < EMOTE_COUNT ? REFUSE_NONE : REFUSE_INDEX;
    case CMD_SORT_BAG: case CMD_CLOSE: case CMD_RELOAD: case CMD_RESPAWN: case CMD_SLEEP: return REFUSE_NONE;
    case CMD_NONE: case CMD_COUNT: break;
    }
    return REFUSE_VALUE;
}

/* Commands that change what belongs to somebody: taking apart, upgrading, wiring, locking. A client offers them only
 * where sim_may(RIGHT_CHANGE, for a lock RIGHT_LOCK) says so. */
int sim_cmd_changes(const sim_cmd *cmd) {
    return cmd->kind == CMD_UPGRADE_PIECE || cmd->kind == CMD_REMOVE_PIECE || cmd->kind == CMD_LINK || cmd->kind == CMD_UNLINK || cmd->kind == CMD_SET_FILTER || cmd->kind == CMD_LOCK;
}

/* Commands that may cost rays to check. More than MAX_SIGHT_TICK of them in one tick is no player's doing. */
int sim_cmd_looks(const sim_cmd *cmd) {
    switch (cmd->kind) {
    case CMD_BUILD: case CMD_UPGRADE_PIECE: case CMD_REPAIR_PIECE: case CMD_REMOVE_PIECE: case CMD_USE_PIECE: case CMD_TOGGLE_DEVICE:
    case CMD_UNLINK: case CMD_SET_FILTER: case CMD_LINK: case CMD_LOCK: return 1;
    case CMD_CRAFT: case CMD_CRAFT_CANCEL: return cmd->b != NONE32;
    default: return 0;
    }
}
