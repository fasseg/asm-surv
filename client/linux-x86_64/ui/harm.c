/* Blows taken and dealt: which side they come from, what a death was, how the last opponent is doing, where one's things
 * lie. Told from events and from what is in the world: the sim keeps neither the cause of a death nor a list of graves. */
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

/* Whoever shot lately: a bullet only tells the direction it came from */
typedef struct shooter { vec3 at; float time; u16 creature, player; u8 turret; } shooter;
static shooter shooters[24]; static int shooter_next;
static float blast_time, land_time, hurt_time; static vec3 blast_at;
static char hurt_by[96], died_of[96];

static void shot_from(vec3 at, u16 def, u16 who, int turret) {
    shooters[shooter_next++ % (int)COUNT(shooters)] = (shooter){ at, g.time, def, who, (u8)turret };
}
static void by_creature(const sim *s, u32 def, char *out, size_t size) {
    const char *const n = s->c->creatures[def].name;
    const char first = (char)(*n | 32);
    snprintf(out, size, "Killed by %s %c%s", strchr("aeiou", first) ? "an" : "a", first, n + 1);
}
static void by_player(const sim *s, u32 who, char *out, size_t size) {
    if (who == g.me) snprintf(out, size, "Killed by your own hand"); else snprintf(out, size, "Killed by %s", person_name(s, person_of(s, who)));
}
static u32 creature_at(const sim *s, vec3 at, float reach) {
    u32 best = NONE32;
    for (u32 i = 0; i < (u32)s->creature_top; i++) {
        const creature *const c = &s->creatures[i];
        const float d = c->used && c->def < s->c->creature_count ? v3_dist(c->body.pos, at) : 1e9f;
        if (d < reach) { reach = d; best = i; }
    }
    return best;
}

static void who_did_it(const sim *s, vec3 from, float points, char *out, size_t size) {
    const vec3 here = me()->body.pos;
    out[0] = 0;
    if (v3_dist(from, here) < 0.15f) {                     /* nobody: the body itself */
        if (points >= 1000) return;                        /* the console */
        snprintf(out, size, g.time - land_time < 0.05f ? "Fell to your death" : me()->in_water ? "Drowned" : "Killed by what you ate");
        return;
    }
    if (g.time - blast_time < 0.3f && v3_dist(from, blast_at) < 1) { snprintf(out, size, "Killed by an explosion"); return; }
    const u32 near = creature_at(s, from, 0.8f);
    if (near != NONE32) { by_creature(s, s->creatures[near].def, out, size); return; }
    for (u32 i = 0; i < (u32)s->player_top; i++) if (i != g.me && player_active(s, i) && v3_dist(s->players[i].body.pos, from) < 0.8f) { by_player(s, i, out, size); return; }
    for (int i = 0; i < s->projectile_top; i++) if (s->projectiles[i].used && s->projectiles[i].kind == PROJ_FIRE && v3_dist(s->projectiles[i].pos, from) < 0.3f) { snprintf(out, size, "Burned to death"); return; }
    const vec3 way = v3_norm(v3_sub(from, v3_add(here, v3(0, 1.2f, 0))));
    const shooter *by = 0;
    float best = 0.85f;
    for (size_t i = 0; i < COUNT(shooters); i++) {
        const shooter *const q = &shooters[i];
        if (q->time <= 0 || g.time - q->time > 5) continue;
        const float along = v3_dot(way, v3_norm(v3_sub(q->at, v3_add(here, v3(0, 1.2f, 0)))));
        if (along > best) { best = along; by = q; }
    }
    if (by && by->turret) snprintf(out, size, "Killed by a turret");
    else if (by && by->player != NOBODY) by_player(s, by->player, out, size);
    else if (by) by_creature(s, by->creature, out, size);
    else {
        u32 bodies[8];
        const int n = phys_sphere(s->phys, from, 0.5f, BODY_BIT(BODY_PIECE), bodies, COUNT(bodies));
        for (int i = 0; i < n; i++) if (!strcmp(s->c->pieces[s->pieces[phys_get(s->phys, bodies[i])->owner].def].id, "spike_trap")) { snprintf(out, size, "Killed by spikes"); return; }
        const u32 likely = creature_at(s, from, 3);         /* online it may have moved on */
        if (likely != NONE32) by_creature(s, s->creatures[likely].def, out, size);
    }
}

/* No blow: whatever drew the most from the body, by the rates of survival.c */
static const char *wasted(const sim *s) {
    const survival *const l = &me()->life;
    const struct { float rate; const char *text; } ways[] = {
        { l->food <= 0 ? 0.10f : 0, "Starved" }, { l->water <= 0 ? 0.20f : 0, "Died of thirst" },
        { 0.06f * (35 - l->body_temp), "Froze to death" }, { 0.12f * (l->body_temp - 39), "Died of the heat" },
        { 0.012f * (l->toxicity - 50), "Poisoned by toxins" }, { l->sheltered ? 0 : 0.35f * s->weather.acid, "Killed by acid rain" },
        { 0.005f * (l->radiation - 30), "Died of radiation" }, { 0.025f * l->bleeding, "Bled to death" }, { 0.006f * (l->infection - 50), "Died of an infection" } };
    int best = 0;
    for (int i = 1; i < (int)COUNT(ways); i++) if (ways[i].rate > ways[best].rate) best = i;
    return ways[best].rate > 0 ? ways[best].text : "";
}

const char *death_cause(void) { return died_of; }

/* --- whom one fights --- */

static struct { u32 index; u16 def; float left, health; } foe = { .index = NONE32 };
/* Online nobody is told how well a creature is, only what hits it: what came in so far is added up */
static struct { float taken; u16 def; } wounds[MAX_CREATURES];

float creature_health(const sim *s, u32 i) {
    const creature *const c = &s->creatures[i];
    const float full = maxf(s->c->creatures[c->def].hp, 1);
    if (!c->used || c->mode == CM_DEAD || c->hp <= 0) return 0;
    return s->rules.online ? clampf(1 - (wounds[i].def == c->def ? wounds[i].taken : 0) / full, 0.03f, 1) : clampf(c->hp / full, 0, 1);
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

typedef struct grave { vec3 at; float beside; } grave;
static grave graves[6]; static int grave_count; static float graves_at;
/* Online the inside of a box is only known while it is open, and an empty one stays where it is */
static u32 emptied[32]; static int emptied_next; static u32 box_open = NONE32; static float open_for; static int box_full;

static int box_mine(const sim *s, u32 i) { const container *const k = &s->containers[i]; return k->used && k->kind == 2 && k->owner == NONE32 && k->player == person_of(s, g.me); }
static int holds(const container *k) { for (int i = 0; i < k->slots; i++) if (!stack_empty(&k->slot[i])) return 1; return 0; }

int grave_empty(const sim *s, u32 at) {
    if (!s->rules.online) return !holds(&s->containers[at]);
    for (size_t i = 0; i < COUNT(emptied); i++) if (emptied[i] == at + 1) return 1;
    return 0;
}

static void grave_add(vec3 at) {
    for (int i = 0; i < grave_count; i++) if (v3_dist(graves[i].at, at) < 6) return;
    if (grave_count == (int)COUNT(graves)) { memmove(graves, graves + 1, sizeof graves - sizeof *graves); grave_count--; }
    graves[grave_count++] = (grave){ .at = at };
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
    if (g.time >= graves_at && g.time < graves_at + 0.5f) return;
    const float dt = graves_at > 0 ? minf(g.time - graves_at, 1) : 0;
    graves_at = g.time;
    if (!s->rules.online) {
        grave_count = 0;
        for (int i = s->layout->loot_count; i < s->container_top; i++) if (box_mine(s, (u32)i) && holds(&s->containers[i])) grave_add(s->containers[i].pos);
        return;
    }
    for (int k = 0; k < grave_count;) {
        grave *const v = &graves[k];
        int boxes = 0, full = 0;
        for (int i = s->layout->loot_count; i < s->container_top; i++) if (box_mine(s, (u32)i) && v3_dist(s->containers[i].pos, v->at) < 6) { boxes++; full += !grave_empty(s, (u32)i); }
        v->beside = !boxes && v3_dist(me()->body.pos, v->at) < 20 ? v->beside + dt : 0;       /* standing there, and there is nothing */
        if ((boxes && !full) || v->beside > 4) memmove(v, v + 1, sizeof *v * (size_t)(--grave_count - k)); else k++;
    }
}

int grave_marks(vec3 *out, int max) {
    const int n = mini(grave_count, max);
    for (int i = 0; i < n; i++) out[i] = graves[grave_count - 1 - i].at;      /* the last death first */
    return n;
}

/* --- all of it --- */

void harm_reset(void) {
    pain_count = shooter_next = grave_count = emptied_next = 0;
    memset(shooters, 0, sizeof shooters); memset(emptied, 0, sizeof emptied); memset(wounds, 0, sizeof wounds);
    blast_time = land_time = hurt_time = -10; graves_at = 0; seeping = 0;
    hurt_by[0] = died_of[0] = 0;
    foe.index = box_open = NONE32;
    hits_told = 0; hits_seen = me()->hits; health_seen = me()->life.health;
    if (g.s->rules.online && me()->life.dead) grave_add(me()->body.pos);
}

void harm_event(const sim *s, const sim_event *e) {
    switch ((event_kind)e->kind) {
    case EV_CREATURE_ATTACK: if (e->value > 0) shot_from(e->pos, e->id, NOBODY, 0); break;
    case EV_SHOT: case EV_BEAM: if (e->who != g.me) shot_from(e->pos, 0, e->who, e->who == NOBODY); break;
    case EV_SWING: if (e->value > 0 && e->who != g.me) shot_from(e->pos, 0, e->who, 0); break;        /* a spear, a grenade */
    case EV_EXPLOSION: blast_time = g.time; blast_at = e->pos; break;
    case EV_LAND: if (e->who == g.me) land_time = g.time; break;
    case EV_PLAYER_HURT:
        if (e->who != g.me) break;
        hits_told++;
        pain_add(e->pos2, e->value, v3_dist(e->pos2, e->pos) < 0.15f);
        hurt_time = g.time;
        who_did_it(s, e->pos2, e->value, hurt_by, sizeof hurt_by);
        break;
    case EV_PLAYER_DIED:
        if (e->who != g.me) break;
        snprintf(died_of, sizeof died_of, "%s", g.time - hurt_time < 0.05f ? hurt_by : wasted(s));
        if (s->rules.online) grave_add(e->pos);
        graves_at = 0;
        break;
    case EV_HIT_CREATURE: {
        if (e->index >= MAX_CREATURES || s->creatures[e->index].def >= s->c->creature_count) break;
        const u16 def = s->creatures[e->index].def;
        if (wounds[e->index].def != def) { wounds[e->index].def = def; wounds[e->index].taken = 0; }
        wounds[e->index].taken += e->value;
        if (e->who == g.me) { foe.index = e->index; foe.def = def; foe.left = 5; foe.health = creature_health(s, e->index); }
        break; }
    case EV_CREATURE_DIED:
        if (e->index >= MAX_CREATURES) break;
        wounds[e->index].taken = 0;
        if (foe.index == e->index) { foe.health = 0; foe.left = 2.5f; }
        break;
    default: break;
    }
}

void harm_frame(const sim *s) {
    for (int i = 0; i < MAX_CREATURES; i++) if (wounds[i].taken > 0 && (!s->creatures[i].used || s->creatures[i].def != wounds[i].def)) wounds[i].taken = 0;
    graves_update(s);
    static int was_dead;                                   /* online the news of it may be ahead of the body */
    if (was_dead && !me()->life.dead) died_of[0] = 0;
    was_dead = me()->life.dead;
}
