/* Blows taken and dealt: which side they come from, what a death was, how the last opponent is doing, where one's things
 * lie. The simulation says of what one died and how well a creature is; online the server says both, and where one's
 * things lie (online_now.left), because one's copy of the world knows only what is near. */
#include "ui/crew.h"
#include "ui/online.h"
#include "ui/screens.h"
#include <stdio.h>

/* --- which side --- */

typedef struct pain { vec3 from; float power, age; u8 plain; } pain;
static pain pains[8]; static int pain_count;
static u8 hits_seen, hits_told; static float health_seen, seeping;

static void pain_add(vec3 from, float points, int plain) {
    if (pain_count == (int)COUNT(pains)) { memmove(pains, pains + 1, sizeof pains - sizeof *pains); pain_count--; }
    pains[pain_count++] = (pain){ .from = from, .power = clampf(points / 35, 0, 1), .plain = (u8)plain };
}

/* An arc may go over the top, where its turns begin anew */
static void arc_around(float cx, float cy, float r, float width, float middle, float half, color c) {
    float a = middle - half, b = middle + half;
    if (a < 0) { ui_arc(cx, cy, r, width, a + 1, 1, c); a = 0; }
    if (b > 1) { ui_arc(cx, cy, r, width, 0, b - 1, c); b = 1; }
    ui_arc(cx, cy, r, width, a, b, c);
}

static void edges(float front, float right, color c) {
    const float d = 190;
    #define SIDE(k) fade(c, clampf(k, 0, 1))
    const color none = c & 0xffffff;
    if (front > 0.02f) ui_gradient((rect){ 0, 0, ui.w, d }, SIDE(front), none, 0);
    if (front < -0.02f) ui_gradient((rect){ 0, ui.h - d, ui.w, d }, none, SIDE(-front), 0);
    if (right > 0.02f) ui_across((rect){ ui.w - d, 0, d, ui.h }, none, SIDE(right));
    if (right < -0.02f) ui_across((rect){ 0, 0, d, ui.h }, SIDE(-right), none);
    #undef SIDE
}

void pain_draw(const sim *s) {
    const player *const p = me();
    /* A blow the events of a tick do not tell: from the console, which acts between two ticks */
    const u8 missed = (u8)(p->hits - hits_seen - hits_told);
    const float lost = health_seen - p->life.health;
    if (!s->rules.online && missed && missed < 128 && lost > 0) pain_add(v3_add(p->body.pos, v3_mul(look_dir(p->yaw - (float)p->hit_from * PI_F / 2, 0), 2)), lost, 0);
    else if (!missed && !hits_told && lost > 0 && lost < 5) seeping += lost;       /* hunger, cold, poison */
    hits_seen = p->hits; hits_told = 0; health_seen = p->life.health;
    if (p->life.dead) { pain_count = 0; seeping = 0; return; }
    if (seeping >= 1) { seeping = 0; pain_add(p->body.pos, 0, 1); }

    for (int i = 0; i < pain_count;) {
        pain *const q = &pains[i];
        const float t = q->age / (q->plain ? 0.9f : 0.9f + 0.35f * q->power);
        q->age += ui.dt;
        if (t >= 1) { memmove(q, q + 1, sizeof *q * (size_t)(--pain_count - i)); continue; }
        i++;
        const float left = 1 - t * t;
        if (q->plain) { const color c = RGBA(150, 20, 10, (u32)(80 * left)); edges(1, 0, c); edges(-1, 0, c); continue; }
        const vec3 to = v3_sub(q->from, p->body.pos);
        const float front = -to.x * sinf(g.eye_yaw) - to.z * cosf(g.eye_yaw), right = to.x * cosf(g.eye_yaw) - to.z * sinf(g.eye_yaw), far_ = maxf(hypotf(front, right), 0.01f);
        edges(front / far_, right / far_, RGBA(186, 20, 10, (u32)((110 + 110 * q->power) * left)));
        if (set.hud <= 0) continue;
        const float turn = atan2f(right, front) / (2 * PI_F), middle = turn < 0 ? turn + 1 : turn, half = 0.055f + 0.05f * q->power, r = 190, width = 12 + 16 * q->power;
        arc_around(ui.w * 0.5f, ui.h * 0.5f, r + 3, width + 6, middle, half + 0.004f, RGBA(20, 2, 2, (u32)(120 * left)));
        arc_around(ui.w * 0.5f, ui.h * 0.5f, r, width, middle, half, RGBA(226, 40, 24, (u32)((190 + 60 * q->power) * left)));
    }
}

/* --- what it was --- */

const char *death_cause(void) {
    static char text[96];
    const player *const p = me();
    text[0] = 0;
    if (p->life.dead) harm_text(g.s, p->harm, p->harm_what, person_of(g.s, g.me), 0, text, sizeof text);
    return text;
}

/* --- whom one fights --- */

static struct { u32 index; u16 def; float left, health; } foe = { .index = NONE32 };

float creature_health(const sim *s, u32 i) {
    const creature *const c = &s->creatures[i];
    if (!c->used || c->mode == CM_DEAD || c->hp <= 0) return 0;
    return clampf(c->hp / maxf(s->c->creatures[c->def].hp, 1), 0, 1);
}

int foe_is(u32 i) { return foe.index == i && foe.left > 0 && foe.health > 0; }

int foe_draw(const sim *s) {
    if (foe.index == NONE32) return 0;
    foe.left -= ui.dt;
    if (foe.left <= 0) { foe.index = NONE32; return 0; }
    const creature *const c = &s->creatures[foe.index];
    if (c->used && c->def == foe.def && foe.health > 0) foe.health = creature_health(s, foe.index);
    if (foe.health <= 0 && !g.win && me()->target.kind == BODY_CREATURE && me()->target.index == foe.index) return 0;      /* the prompt names the dead one */
    const float a = minf(1, foe.left * 2), cx = ui.w * 0.5f, w = 240;
    const char *const name = s->c->creatures[foe.def].name;
    char text[80];
    snprintf(text, sizeof text, foe.health > 0 ? "%s" : "%s, dead", name);
    ui_box((rect){ cx - w * 0.5f - 14, 80, w + 28, foe.health > 0 ? 46 : 30 }, RGBA(10, 12, 13, (u32)(170 * a)), 4);
    ui_text(cx, 84, 18, fade(C_TEXT, a), CENTER, text);
    if (foe.health > 0) ui_bar((rect){ cx - w * 0.5f, 110, w, 9 }, foe.health, fade(C_BAD, a));
    return 1;
}

/* --- one's things --- */

static vec3 graves[6]; static int grave_count; static float graves_at;
/* Online the inside of a box is only known while it is open: one that was seen empty reads so until it goes, or until the
 * next death, after which the same number may be a full one. The server says so a second later (looted, items.c) */
static u32 emptied[32]; static int emptied_next; static u32 box_open = NONE32; static float open_for; static int box_full;

static int box_mine(const sim *s, u32 i) { const container *const k = &s->containers[i]; return k->used && k->kind == 2 && k->owner == NONE32 && k->player == person_of(s, g.me); }
static int holds(const container *k) { for (int i = 0; i < k->slots; i++) if (!stack_empty(&k->slot[i])) return 1; return 0; }

int grave_empty(const sim *s, u32 at) {
    if (!s->rules.online) return !holds(&s->containers[at]);
    if (!s->containers[at].looted) return 1;
    for (size_t i = 0; i < COUNT(emptied); i++) if (emptied[i] == at + 1) return 1;
    return 0;
}

static void graves_update(const sim *s) {
    const u32 open = me()->open_container;
    if (s->rules.online && open < MAX_CONTAINERS && box_mine(s, open)) {
        if (open != box_open) { box_open = open; open_for = 0; box_full = 0; }
        open_for += ui.dt;
        const int full = holds(&s->containers[open]);
        if (!full && (box_full || open_for > 0.8f) && !grave_empty(s, open)) emptied[emptied_next++ % (int)COUNT(emptied)] = open + 1;
        if (full) for (size_t i = 0; i < COUNT(emptied); i++) if (emptied[i] == open + 1) emptied[i] = 0;
        box_full = full;
    } else box_open = NONE32;
    for (size_t i = 0; i < COUNT(emptied); i++) if (emptied[i] && !s->containers[emptied[i] - 1].used) emptied[i] = 0;      /* gone, and the number is another's next */
    /* The places, the last death first: the server's word, or alone what lies in the world, the highest box first */
    if (s->rules.online) { grave_count = mini(online_now.left_count, (int)COUNT(graves)); memcpy(graves, online_now.left, sizeof graves[0] * (size_t)grave_count); return; }
    if (g.time >= graves_at && g.time < graves_at + 0.5f) return;
    graves_at = g.time;
    grave_count = 0;
    for (int i = s->container_top - 1; i >= s->layout->loot_count && grave_count < (int)COUNT(graves); i--) {
        if (!box_mine(s, (u32)i) || !holds(&s->containers[i])) continue;
        int near = 0;
        for (int k = 0; k < grave_count && !near; k++) near = v3_dist(graves[k], s->containers[i].pos) < 6;
        if (!near) graves[grave_count++] = s->containers[i].pos;
    }
}

int grave_marks(vec3 *out, int max) {
    const int n = mini(grave_count, max);
    for (int i = 0; i < n; i++) out[i] = graves[i];
    return n;
}

/* --- all of it --- */

void harm_reset(void) {
    pain_count = grave_count = emptied_next = 0;
    memset(emptied, 0, sizeof emptied);
    graves_at = 0; seeping = 0;
    foe.index = box_open = NONE32;
    hits_told = 0; hits_seen = me()->hits; health_seen = me()->life.health;
}

void harm_event(const sim *s, const sim_event *e) {
    switch ((event_kind)e->kind) {
    case EV_PLAYER_HURT:
        if (e->who != g.me) break;
        hits_told++;
        pain_add(e->pos2, e->value, v3_dist(e->pos2, e->pos) < 0.15f);
        break;
    case EV_PLAYER_DIED: if (e->who == g.me) { graves_at = 0; memset(emptied, 0, sizeof emptied); } break;
    case EV_HIT_CREATURE:
        if (e->index >= MAX_CREATURES || s->creatures[e->index].def >= s->c->creature_count || e->who != g.me) break;
        foe.index = e->index; foe.def = s->creatures[e->index].def; foe.left = 5; foe.health = creature_health(s, e->index);
        break;
    case EV_CREATURE_DIED:
        if (e->index < MAX_CREATURES && foe.index == e->index) { foe.health = 0; foe.left = 2.5f; }
        break;
    default: break;
    }
}

void harm_frame(const sim *s) { graves_update(s); }
