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

static void judge(interest *it, const sim *s, vec3 eye, vec3 eye_vel, vec3 feet, vec3 vel, float height, u32 tick, int *targets, u32 turn, u32 *last, u8 *see) {
    const float d = v3_dist(eye, feet);
    if (d > INTEREST_RANGE + (*see ? 20 : 0)) { *see = 0; *last = 0; return; }
    if (d < INTEREST_NEAR) { *last = tick + 1; *see = 1; return; }
    /* Those never looked at come first, then everybody in turn */
    if (*targets > 0 && (!*last || turn % 4 == tick / 6 % 4)) {
        (*targets)--;
        if (in_view(it, s, eye, eye_vel, feet, vel, height)) *last = tick + 1;
        else if (!*last) *last = 1;                                   /* looked at, and hidden from the start */
    }
    *see = *last > 1 && tick + 1 - *last < INTEREST_HIDE_TICKS;
}

void interest_update(interest *it, const sim *s, u32 who, u32 tick, int targets) {
    const vec3 eye = player_eye(s, who), eye_vel = s->players[who].body.vel;
    for (u32 n = 0; n < MAX_PLAYERS; n++) {
        const u32 i = (n + it->cursor) % MAX_PLAYERS;
        const player *p = &s->players[i];
        if (i == who || !player_active(s, i)) { it->see_player[i] = 0; it->last_player[i] = 0; continue; }
        judge(it, s, eye, eye_vel, p->body.pos, p->body.vel, p->crouching ? 1.2f : 1.8f, tick, &targets, i, &it->last_player[i], &it->see_player[i]);
    }
    for (u32 n = 0; n < MAX_CREATURES; n++) {
        const u32 i = (n + it->cursor) % MAX_CREATURES;
        const creature *c = &s->creatures[i];
        if (!c->used) { it->see_creature[i] = 0; it->last_creature[i] = 0; continue; }
        judge(it, s, eye, eye_vel, c->body.pos, c->body.vel, maxf(s->c->creatures[c->def].height, 0.5f), tick, &targets, i, &it->last_creature[i], &it->see_creature[i]);
    }
    it->cursor += 17;
}
