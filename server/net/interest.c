#include "net/interest.h"

#define MARGIN 2.0f                 /* metres to either side of a target that also count as seeing it */

static int line_free(const sim *s, vec3 from, vec3 to) {
    ray_hit hit;
    const vec3 d = v3_sub(to, from);
    const float len = v3_len(d);
    if (len < 0.5f) return 1;
    return !phys_raycast(s->phys, from, v3_mul(d, 1 / len), len - 0.3f, BODY_SOLID, PHYS_NONE, &hit);
}
int interest_sight(const sim *s, vec3 eye, vec3 feet, float height) { return line_free(s, eye, v3_add(feet, v3(0, height * 0.6f, 0))); }

/* Seen now, or about to be: the lines go to head and chest, to both sides of the body, to where it will be in half
 * a second, and from where the eye will be in a third. Whoever steps out of cover is there before he is in view. */
static int in_view(interest *it, const sim *s, vec3 eye, vec3 eye_vel, vec3 feet, vec3 vel, float height) {
    const vec3 chest = v3_add(feet, v3(0, height * 0.6f, 0)), head = v3_add(feet, v3(0, height * 0.95f, 0));
    vec3 side = v3(chest.z - eye.z, 0, eye.x - chest.x);
    const float len = v3_len(side);
    side = len > 0.01f ? v3_mul(side, MARGIN / len) : v3(MARGIN, 0, 0);
    const vec3 to[5] = { head, chest, v3_add(chest, side), v3_sub(chest, side), v3_mad(chest, vel, 0.5f) };
    for (int i = 0; i < 5; i++) { it->rays++; if (line_free(s, eye, to[i])) return 1; }
    it->rays++;
    return line_free(s, v3_mad(eye, eye_vel, 0.33f), chest);
}

/* One target per call. Returns 0 when it is decided without a ray (out of range, close by), else 1: it wants a look. */
static int sorted(interest *it, const sim *s, u32 id, u32 tick, vec3 eye, vec3 *feet, vec3 *vel, float *height) {
    u32 *const last = id < MAX_PLAYERS ? &it->last_player[id] : &it->last_creature[id - MAX_PLAYERS];
    u8 *const see = id < MAX_PLAYERS ? &it->see_player[id] : &it->see_creature[id - MAX_PLAYERS];
    if (id < MAX_PLAYERS) {
        const player *p = &s->players[id];
        if (!player_active(s, id)) { *see = 0; *last = 0; return 0; }
        *feet = p->body.pos; *vel = p->body.vel; *height = p->crouching ? 1.2f : 1.8f;
    } else {
        const creature *c = &s->creatures[id - MAX_PLAYERS];
        if (!c->used) { *see = 0; *last = 0; return 0; }
        *feet = c->body.pos; *vel = c->body.vel; *height = maxf(s->c->creatures[c->def].height, 0.5f);
    }
    const float d = v3_dist(eye, *feet);
    if (d > INTEREST_RANGE + (*see ? 20 : 0)) { *see = 0; *last = 0; return 0; }
    if (d < INTEREST_NEAR) { *last = tick + 1; *see = 1; return 0; }
    return 1;
}

/* Looks cost rays, and a crowd is many targets: each round has `targets` looks. Those not told of at the moment come
 * first, in turn, so that whoever steps out of cover is found within a round or two; the rest go to those that are
 * told of, to notice when one has been out of view for INTEREST_HIDE_TICKS. Who is not looked at stays as he was. */
void interest_update(interest *it, const sim *s, u32 who, u32 tick, int targets, u32 creatures) {
    const u32 IDS = MAX_PLAYERS + (u32)mini((int)creatures, MAX_CREATURES);
    const vec3 eye = player_eye(s, who), eye_vel = s->players[who].body.vel;
    int left = maxi(targets - 2, 1), waiting = 0;
    u32 next = it->cursor;
    vec3 feet, vel; float height;
    for (u32 n = 0; n < IDS; n++) {
        const u32 id = (it->cursor + n) % IDS;
        u32 *const last = id < MAX_PLAYERS ? &it->last_player[id] : &it->last_creature[id - MAX_PLAYERS];
        u8 *const see = id < MAX_PLAYERS ? &it->see_player[id] : &it->see_creature[id - MAX_PLAYERS];
        if (id == who) { *see = 0; *last = 0; continue; }
        if (!sorted(it, s, id, tick, eye, &feet, &vel, &height) || *see) continue;
        if (left <= 0) { if (!waiting++) next = id; continue; }          /* its turn is the next round's first */
        left--; targets--;
        if (in_view(it, s, eye, eye_vel, feet, vel, height)) { *last = tick + 1; *see = 1; }
        else if (!*last) *last = 1;                                       /* looked at, and hidden from the start */
    }
    it->cursor = waiting ? next : (it->cursor + 1) % IDS;
    left = maxi(targets, 2);
    next = it->cursor_seen;
    for (u32 n = 0; n < IDS && left > 0; n++) {
        const u32 id = (it->cursor_seen + n) % IDS;
        u32 *const last = id < MAX_PLAYERS ? &it->last_player[id] : &it->last_creature[id - MAX_PLAYERS];
        u8 *const see = id < MAX_PLAYERS ? &it->see_player[id] : &it->see_creature[id - MAX_PLAYERS];
        if (id == who || !*see || *last == tick + 1 || !sorted(it, s, id, tick, eye, &feet, &vel, &height)) continue;
        left--;
        next = id + 1;
        if (in_view(it, s, eye, eye_vel, feet, vel, height)) *last = tick + 1;
        else if (tick + 1 - *last >= INTEREST_HIDE_TICKS) *see = 0;
    }
    it->cursor_seen = next % IDS;
}
