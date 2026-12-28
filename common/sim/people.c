/* Who is who, crews, and what belongs to whom.
 * Everybody who ever joined has a record (`person`) whose index is what pieces, graves and queued work name as their
 * owner. A person is in the world (a slot, online), away with the slot kept, or away with all they have in the record.
 * Rights are one rule, sim_may, asked by check.c for what comes from outside and by the modules for what they do
 * themselves. A game alone has person 0 and none of this: every function here is nothing or "yes" without rules.online.
 * Written against people who want to spoil the game for others without breaking a single rule of damage:
 * - nothing can be built on another's ground or close around it (claim_problem), nor where people arrive;
 * - what somebody builds in another's base is that one's once they part, so nobody leaves locked walls behind;
 *   but for that a piece is its builder's. What the console (cmd.trusted) puts there is the holder's from the start;
 * - one sweep a tick at most looks at who owns what, however many crews change (rights_dirty), and nobody changes
 *   crew more often than every ten seconds;
 * - a record with something built is never given away to make room for a new key. */
#include "sim/sim.h"
#include <stdio.h>
#include <strings.h>

enum { LINGER = 30 * SIM_HZ, FIGHT = 300 * SIM_HZ, INVITE = 120 * SIM_HZ, CREW_PAUSE = 10 * SIM_HZ, GRACE = 60 * SIM_HZ, RIGHTS_SLACK = 5 * SIM_HZ,
       UNSTUCK_WAIT = 15 * SIM_HZ, UNSTUCK_PAUSE = 1800 * SIM_HZ,
       OWN_PIECES = 3000, OWN_DEVICES = 400, OWN_BASES = 8,
       CLAIM_PIECES = 6 };                       /* a base of fewer keeps strangers one square away, a real one two */
#define DAY_TICKS (86400ull * SIM_HZ)
#define FOUNDER_AWAY (14 * DAY_TICKS)            /* a founder gone that long can be replaced by any member */
#define RUIN_ROUND 4096u                         /* ticks in which decay looks at every piece once */

static void part(sim *s, u32 p, crew_news why);
static u64 maxu64(u64 a, u64 b) { return a > b ? a : b; }
static u64 minu64(u64 a, u64 b) { return a < b ? a : b; }

static int has_key(const u8 *id) { static const u8 none[32]; return id && memcmp(id, none, 32); }
static person *of(sim *s, u32 p) { return p < MAX_PEOPLE && s->people[p].used ? &s->people[p] : 0; }
static crew *crew_at(const sim *s, u32 plus1) { return plus1 && plus1 <= MAX_CREWS && s->crews[plus1 - 1].used ? (crew *)&s->crews[plus1 - 1] : 0; }

u32 person_slot(const sim *s, u32 p) {
    if (p >= MAX_PEOPLE || !s->people[p].used) return NOBODY;
    const u32 slot = s->people[p].slot;
    return player_active(s, slot) ? slot : NOBODY;
}

player *person_state(sim *s, u32 p) {
    person *const q = of(s, p);
    return !q ? 0 : q->slot < MAX_PLAYERS ? &s->players[q->slot] : &q->saved;
}

int friends(const sim *s, u32 a, u32 b) {
    if (a >= MAX_PEOPLE || b >= MAX_PEOPLE) return 0;
    return a == b || (s->people[a].crew && s->people[a].crew == s->people[b].crew);
}

/* Names are shown to others and may end up in front of a language model: nothing but plain letters gets through,
 * so no line break, no control code and no look-alike from another alphabet can hide in one. */
int sim_name_clean(char out[NAME_SIZE], const char *in, size_t size) {
    int n = 0, gap = 0;
    for (size_t i = 0; in && i < size && in[i] && n < NAME_SIZE - 1; i++) {
        const unsigned char ch = (unsigned char)in[i];
        if (ch == ' ' || ch == '\t') { gap = n > 0; continue; }
        if (ch < ' ' || ch > '~') continue;
        if (gap) { if (n >= NAME_SIZE - 2) break; out[n++] = ' '; gap = 0; }
        out[n++] = (char)ch;
    }
    memset(out + n, 0, (size_t)(NAME_SIZE - n));
    return n;
}

void people_first(sim *s) {
    memset(&s->people[0], 0, sizeof s->people[0]);
    s->people[0].used = 1;
    s->people[0].rights = 0u - CREW_PAUSE;
    s->players[0].person = 0;
    s->people_top = 1;
}

/* --- what belongs to whom --- */

/* Whose a piece is in effect. In a base held by somebody who is no friend of its builder it is the holder's: the
 * sweep writes that down within the tick, and until then nobody gets anything out of the gap. */
static u32 owner_of(const sim *s, const piece *p) {
    const u32 o = p->owner < MAX_PEOPLE && s->people[p->owner].used ? p->owner : NOBODY, h = base_holder(s, p->base);
    return o != NOBODY && h < MAX_PEOPLE && s->people[h].used && o != h && !friends(s, o, h) ? h : o;
}

u32 piece_whose(const sim *s, u32 i) { return i < (u32)s->piece_top && s->pieces[i].used ? owner_of(s, &s->pieces[i]) : NOBODY; }

static int may(const sim *s, u32 me, const piece *p, right_kind what) {
    const u32 o = owner_of(s, p);
    if (o == NOBODY || me == o) return 1;        /* the world's, a ruin, one's own */
    if (me >= MAX_PEOPLE) return 0;
    const person *const q = &s->people[me];
    const int kin = friends(s, me, o), holds = me == base_holder(s, p->base);
    if (what == RIGHT_LOCK) return holds;         /* and the owner, above */
    if (what == RIGHT_CHANGE) return holds || (kin && p->lock != LOCK_PRIVATE);
    if (p->lock == LOCK_ALL || (kin && p->lock == LOCK_CREW)) return 1;
    /* Who just parted from a crew still gets out through its doors, and its people out through theirs */
    if (s->tick >= q->grace_until || p->def >= s->c->piece_count || s->c->pieces[p->def].shape != SHAPE_DOOR) return 0;
    const crew *const old = crew_at(s, q->grace_crew);
    return q->grace_person == o + 1 || (old && old->since + GRACE <= q->grace_until && s->people[o].crew == q->grace_crew);
}

int sim_may(const sim *s, u32 who, u32 i, right_kind what) {
    if (!s->rules.online) return 1;
    if (i >= (u32)s->piece_top || !s->pieces[i].used) return 0;
    return may(s, person_of(s, who), &s->pieces[i], what);
}

static int fresh(const sim *s, u32 stamp) { return (u32)s->tick - stamp < RIGHTS_SLACK; }
static int person_fresh(const sim *s, u32 p) {
    if (p >= MAX_PEOPLE || !s->people[p].used) return 0;
    const crew *const c = crew_at(s, s->people[p].crew);
    return fresh(s, s->people[p].rights) || (c && fresh(s, c->changed));
}

/* A piece's number is used again, a lock is set, a crew parts: for a few seconds after any of it somebody honest may
 * still send what they were allowed a moment ago. bases[].changed moves with every piece that joins. */
int sim_rights_fresh(const sim *s, u32 who, u32 i) {
    if (i >= (u32)s->piece_top || !s->pieces[i].used) return 1;
    const piece *const p = &s->pieces[i];
    if (person_fresh(s, person_of(s, who)) || person_fresh(s, p->owner) || person_fresh(s, base_holder(s, p->base))) return 1;
    return p->base < MAX_BASES && fresh(s, s->bases[p->base].changed);
}

/* 1: a player did it, or what is theirs (*person: who, NOBODY when their record is gone). 0: the world, a creature */
static int by_whom(const sim *s, u32 by, u32 *from) {
    if (by < MAX_PLAYERS) { *from = person_of(s, by); return 1; }
    if ((by & ~0xffffu) == BY_PERSON) { *from = by & 0xffffu; return 1; }
    return 0;
}

int may_hurt(const sim *s, u32 by, u32 victim) {
    u32 from;
    if (!s->rules.online) return by >= MAX_PLAYERS || by == victim || s->rules.pvp;
    if (by == victim || !by_whom(s, by, &from)) return 1;                         /* one's own blast; the world */
    return s->rules.pvp && !friends(s, from, person_of(s, victim));             /* a crew, its turrets and traps spare their own */
}

int may_break(const sim *s, u32 by, u32 i) {
    if (i >= MAX_PIECES) return 1;
    if (!s->rules.online) {
        if (by >= MAX_PLAYERS) return 1;         /* creatures, weather, the world */
        const u32 owner = s->pieces[i].owner;
        return owner >= MAX_PLAYERS || owner == by || s->rules.raze;
    }
    u32 from;
    if (!by_whom(s, by, &from)) return 1;
    const u32 o = owner_of(s, &s->pieces[i]);
    return o == NOBODY || friends(s, from, o) || s->rules.raze;
}

void fight_mark(sim *s, u32 by, u32 victim) {
    if (!s->rules.online || by == victim) return;
    if (by < MAX_PLAYERS && s->players[by].used) s->players[by].fight_until = s->tick + FIGHT;
    if (victim < MAX_PLAYERS && s->players[victim].used) s->players[victim].fight_until = s->tick + FIGHT;
}

void person_bed(sim *s, u32 p, u32 bed) {
    player *const me = person_state(s, p);
    if (!me) return;
    const u32 old = me->bed_piece;
    if (old < (u32)s->piece_top && s->pieces[old].used && s->pieces[old].device < MAX_DEVICES && s->devices[s->pieces[old].device].user == p + 1) s->devices[s->pieces[old].device].user = 0;
    me->bed_piece = bed;
    if (bed == NONE32) me->spawn = player_shore(s, NOBODY);      /* not where the bed was */
    if (bed < (u32)s->piece_top && s->pieces[bed].used && s->pieces[bed].device < MAX_DEVICES) s->devices[s->pieces[bed].device].user = (u16)(p + 1);
}

/* A bed that is no longer theirs to sleep in is no place to wake up in either. Theirs it is by the rule that let them
 * lie down (sim_may_open): whoever holds the base sleeps in any bed of it, also a private one. The sweep after loading
 * took such a bed away, and a loaded game went on differently from the one that was saved */
static void bed_lost(sim *s, u32 p) {
    player *const me = person_state(s, p);
    if (!me || me->bed_piece >= (u32)s->piece_top || !s->pieces[me->bed_piece].used) return;
    const piece *const bed = &s->pieces[me->bed_piece];
    if (may(s, p, bed, RIGHT_USE) || may(s, p, bed, RIGHT_LOCK)) return;
    person_bed(s, p, NONE32);
}

void people_recount(sim *s) {
    for (int i = 0; i < s->people_top; i++) s->people[i].pieces = s->people[i].devices = 0;
    for (int i = 0; i < s->piece_top; i++) {
        const piece *const p = &s->pieces[i];
        if (!p->used || p->owner >= MAX_PEOPLE || !s->people[p->owner].used) continue;
        s->people[p->owner].pieces++;
        s->people[p->owner].devices += p->device != NONE16;
    }
}

static u32 device_owner(const sim *s, u32 d) { return d < MAX_DEVICES && s->devices[d].used && s->devices[d].piece < (u32)s->piece_top ? owner_of(s, &s->pieces[s->devices[d].piece]) : NOBODY; }

/* After crews changed: what stands in a base whose holder is no friend of its builder any more is the holder's, cables
 * between people who are no friends are cut, and nobody keeps a bed where they may not sleep. */
static void sweep(sim *s) {
    s->rights_dirty = 0;
    for (int i = 0; i < s->piece_top; i++) {
        piece *const p = &s->pieces[i];
        if (!p->used || p->owner >= MAX_PEOPLE) continue;
        const u32 o = owner_of(s, p);
        if (o == p->owner) continue;
        p->owner = (u16)o;
        if (p->base < MAX_BASES) s->bases[p->base].changed = (u32)s->tick;
    }
    for (int i = 0; i < s->link_top; i++) {
        link *const l = &s->links[i];
        if (!l->used) continue;
        const u32 a = device_owner(s, l->a), b = device_owner(s, l->b);
        if (a < MAX_PEOPLE && b < MAX_PEOPLE && !friends(s, a, b)) { l->used = 0; s->network_dirty = 1; }
    }
    for (int i = 0; i < s->people_top; i++) if (s->people[i].used) bed_lost(s, (u32)i);
    people_recount(s);
}

/* A base they held goes to whoever of the others has built most of it, with what they built in it: left to nobody,
 * the floor under the others' walls would be anybody's to take apart, and the next stranger to add a plank would hold
 * the base. What they built in another's base is that holder's, and all else is nobody's: ruins. */
static void ruin(sim *s, u32 p) {
    for (int b = 0; b < s->base_top; b++) {
        if (!s->bases[b].used || s->bases[b].holder != p + 1) continue;
        struct { u16 who; u32 n; } heir[CREW_SIZE] = { 0 };
        int heirs = 0, best = -1;
        for (int i = 0; i < s->piece_top; i++) {
            const piece *const q = &s->pieces[i];
            if (!q->used || q->base != b || q->owner == p || q->owner >= MAX_PEOPLE || !s->people[q->owner].used) continue;
            int k = 0;
            while (k < heirs && heir[k].who != q->owner) k++;
            if (k == heirs) { if (heirs == CREW_SIZE) continue; heir[heirs++].who = q->owner; }
            heir[k].n++;
        }
        for (int k = 0; k < heirs; k++) if (best < 0 || heir[k].n > heir[best].n) best = k;
        s->bases[b].holder = best < 0 ? 0 : (u16)(heir[best].who + 1);
        s->bases[b].changed = (u32)s->tick;
        s->rights_dirty |= best >= 0;              /* and what the others built in it is theirs by the usual rule */
    }
    for (int i = 0; i < s->piece_top; i++) {
        piece *const q = &s->pieces[i];
        if (!q->used || q->owner != p) continue;
        const u32 h = base_holder(s, q->base);
        const int theirs = h < MAX_PEOPLE && h != p && s->people[h].used;
        q->owner = theirs ? (u16)h : NOBODY;
        if (theirs) { s->people[h].pieces++; s->people[h].devices += q->device != NONE16; }
    }
    s->people[p].pieces = s->people[p].devices = 0;
}

/* Nothing names that person afterwards: the index goes to whoever comes next */
static void forget(sim *s, u32 p) {
    person *const q = &s->people[p];
    if (q->crew) part(s, p, CREW_LEFT);
    if (q->pieces) ruin(s, p);
    person_bed(s, p, NONE32);
    for (int i = s->layout->loot_count; i < s->container_top; i++) {
        container *const c = &s->containers[i];
        if (c->used && c->kind == 2 && c->owner == NONE32 && c->player == p) c->player = NOBODY;
    }
    for (int i = 0; i < s->device_top; i++) {
        device *const d = &s->devices[i];
        if (!d->used) continue;
        if (d->user == p + 1) d->user = 0;
        for (int k = 0; k < QUEUE_LEN && d->queue[k].count; k++) if (d->queue[k].who == p) d->queue[k].who = NOBODY;
    }
    for (int i = 0; i < s->drop_top; i++) if (s->drops[i].from == p + 1) s->drops[i].from = 0;
    for (int i = 0; i < s->projectile_top; i++) if (s->projectiles[i].used && s->projectiles[i].from_player && s->projectiles[i].owner == p) s->projectiles[i].used = 0;   /* their mines and fires */
    for (int k = 0; k < 5; k++) if (s->climate_by[k].person == p + 1) s->climate_by[k].person = 0;     /* the name stays */
    for (int i = 0; i < s->people_top; i++) if (s->people[i].grace_person == p + 1) s->people[i].grace_person = 0;
    memset(q, 0, sizeof *q);
    while (s->people_top > 0 && !s->people[s->people_top - 1].used) s->people_top--;
}

/* Room for one more record: whoever has no slot and nothing built goes, those without a key first, then who played
 * least, then who was away longest. Keys cost nothing, so a flood of new ones only ever pushes out its own kind. */
static int evict(sim *s) {
    int best = -1;
    for (int i = 0; i < s->people_top; i++) {
        const person *const q = &s->people[i];
        if (!q->used || q->slot < MAX_PLAYERS || q->pieces) continue;
        if (best < 0) { best = i; continue; }
        const person *const b = &s->people[best];
        const int ka = has_key(q->saved.id), kb = has_key(b->saved.id);
        if (ka != kb ? !ka : q->played != b->played ? q->played < b->played : q->seen < b->seen) best = i;
    }
    if (best >= 0) forget(s, (u32)best);
    return best;
}

/* --- coming and going --- */

static void slot_cleared(sim *s, u32 slot) {
    for (int i = 0; i < s->creature_top; i++) if (s->creatures[i].used && s->creatures[i].target == slot) s->creatures[i].target = NOBODY;
    for (int b = 0; b < s->base_top; b++) if (s->bases[b].used && s->bases[b].who == slot) s->bases[b].who = NOBODY;
    s->hold[slot] = 0;
    memset(&s->players[slot], 0, sizeof s->players[slot]);
    while (s->player_top > 0 && !s->players[s->player_top - 1].used) s->player_top--;
}

/* A slot for somebody who comes: a free one, else that of whoever has been away longest, who moves into their record */
static int slot_for(sim *s) {
    int old = -1;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!s->players[i].used) return i;
        if (s->players[i].online) continue;
        const person *const q = of(s, s->players[i].person);
        if (old < 0 || !q || q->seen < s->people[s->players[old].person].seen) old = i;
    }
    if (old < 0) return -1;
    const u32 p = s->players[old].person;
    person *const q = of(s, p);
    if (q && has_key(s->players[old].id)) { q->saved = s->players[old]; q->slot = NOBODY; }
    else if (q) { q->slot = NOBODY; forget(s, p); }          /* without a key nobody can come back for it */
    slot_cleared(s, (u32)old);
    return old;
}

/* Without a key they still differ: by their number */
static u32 look_for(const player *p) {
    u8 id[32] = { (u8)p->person, (u8)(p->person >> 8), 1 };
    return sim_look_of(has_key(p->id) ? p->id : id);
}
void person_look(player *p) { if (!p->look) p->look = look_for(p); }
void person_key(player *p, const u8 id[32]) {
    if (p->look == look_for(p)) p->look = 0;     /* that was a look for somebody unknown */
    memcpy(p->id, id, sizeof p->id);
    person_look(p);
}

static int arrive(sim *s, const u8 *id, const char *name, int take) {
    int slot = 0;
    while (slot < MAX_PLAYERS && s->players[slot].used) slot++;
    if (slot >= MAX_PLAYERS && (!take || (slot = slot_for(s)) < 0)) return -1;
    int p = 0;
    while (p < MAX_PEOPLE && s->people[p].used) p++;
    if (p >= MAX_PEOPLE && (p = evict(s)) < 0) return -1;
    person *const q = &s->people[p];
    memset(q, 0, sizeof *q);
    q->used = 1; q->slot = (u16)slot; q->rights = (u32)s->tick - CREW_PAUSE; q->seen = s->tick;
    if (name) sim_name_clean(q->name, name, NAME_SIZE);
    s->people_top = maxi(s->people_top, p + 1);
    player_start(s, (u32)slot);
    player *const me = &s->players[slot];
    me->person = (u16)p; me->since = s->tick;
    if (has_key(id)) memcpy(me->id, id, sizeof me->id);
    me->look = look_for(me);
    return slot;
}

int sim_player_add(sim *s) { return s->rules.online ? arrive(s, 0, 0, 0) : -1; }

static void quiet(sim *s, u32 who) {
    player *const p = &s->players[who];
    station_left(s, who);
    p->open_container = p->open_device = NONE32;
    p->life.sleeping = 0;
    player_rise(s, who);                         /* nobody blocks a chair by leaving */
    p->body.vel = v3(0, 0, 0);
    p->swing = p->reload = p->draw = 0;
    p->unstuck_at = 0;
    p->target = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
}

void sim_player_leave(sim *s, u32 who) {
    if (!player_active(s, who)) return;
    player *const p = &s->players[who];
    quiet(s, who);
    sim_emit_by(s, who, EV_PLAYER_GONE, p->body.pos, 0, 0, 0);
    p->online = p->leaving = 0;
    p->vanish_at = 0;
    person *const q = of(s, p->person);
    if (q && s->rules.online) { q->seen = s->tick; q->played += s->tick - p->since; }
}

void sim_player_logout(sim *s, u32 who) {
    if (!s->rules.online || !player_active(s, who) || s->players[who].leaving) return;
    player *const p = &s->players[who];
    quiet(s, who);
    p->leaving = 1;
    /* Fixed now: whoever strikes the body afterwards does not keep it here a second longer */
    p->vanish_at = maxu64(s->tick + LINGER, minu64(p->fight_until, s->tick + FIGHT));
}

/* The world went on without them: where they stood there may be a wall now. */
int sim_player_return(sim *s, u32 who) {
    if (who >= MAX_PLAYERS || !s->players[who].used) return 0;
    player *const p = &s->players[who];
    if (p->online) { p->leaving = 0; p->vanish_at = 0; return 1; }
    const vec3 left = p->body.pos;
    for (int i = 0; i < 400; i++) {
        const float r = 0.5f * sqrtf((float)i), a = (float)i * 2.399963f;
        vec3 at = v3(left.x + r * cosf(a), left.y, left.z + r * sinf(a));
        at.y = maxf(at.y, terrain_height(s->ground, at.x, at.z));
        u32 body[1];
        if (phys_sphere(s->phys, v3_add(at, v3(0, 1, 0)), 0.7f, BODY_SOLID & ~BODY_BIT(BODY_TERRAIN), body, 1)) continue;
        int taken = 0;
        for (u32 k = 0; k < (u32)s->player_top && !taken; k++) taken = k != who && player_active(s, k) && v3_dist(s->players[k].body.pos, at) < 0.8f;
        if (taken) continue;
        p->body = (capsule_state){ .pos = at, .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
        break;
    }
    p->online = 1;
    p->fall_speed = 0;
    p->since = s->tick;
    person *const q = of(s, p->person);
    if (q) q->gone = 0;
    return 1;
}

int sim_player_join(sim *s, const u8 id[32], const char *name) {
    if (!s->rules.online) return -1;
    char clean[NAME_SIZE];
    const int named = sim_name_clean(clean, name, NAME_SIZE);
    if (!has_key(id)) return arrive(s, 0, name, 1);
    int p = 0;
    while (p < s->people_top && !(s->people[p].used && !memcmp(person_state(s, (u32)p)->id, id, 32))) p++;
    if (p >= s->people_top) return arrive(s, id, name, 1);
    person *const q = &s->people[p];
    int slot = q->slot;
    if (slot < MAX_PLAYERS && s->players[slot].online && !s->players[slot].leaving) return -1;       /* twice in the world */
    if (slot >= MAX_PLAYERS) {
        if ((slot = slot_for(s)) < 0) return -1;
        s->players[slot] = q->saved;
        memset(&q->saved, 0, sizeof q->saved);
        s->players[slot].person = (u16)p;
        q->slot = (u16)slot;
        s->player_top = maxi(s->player_top, slot + 1);
    }
    if (named) memcpy(q->name, clean, NAME_SIZE);
    sim_player_return(s, (u32)slot);
    return slot;
}

/* --- crews --- */

static void tell(sim *s, u32 p, u32 c, crew_news what, u32 about, const char *name) {
    const u32 slot = person_slot(s, p);
    if (slot >= MAX_PLAYERS) return;
    sim_event *const e = sim_emit_to(s, slot, EV_CREW, s->players[slot].body.pos, c, (u16)what, (float)about);
    e->who = (u16)person_slot(s, about);
    snprintf(e->text, sizeof e->text, "%s", name);
}
static void tell_all(sim *s, u32 c, crew_news what, u32 about) {
    const crew *const k = &s->crews[c];
    for (int m = 0; m < k->count; m++) tell(s, k->member[m], c, what, about, about < MAX_PEOPLE ? s->people[about].name : "");
}

static void part(sim *s, u32 p, crew_news why) {
    person *const q = &s->people[p];
    crew *const c = crew_at(s, q->crew);
    const u32 ci = q->crew - 1u;
    if (!c) { q->crew = 0; return; }
    tell_all(s, ci, why, p);
    int at = 0;
    while (at < c->count && c->member[at] != p) at++;
    for (int k = at; k + 1 < c->count; k++) c->member[k] = c->member[k + 1];
    if (at < c->count) c->count--;
    q->crew = 0;
    q->rights = c->changed = (u32)s->tick;
    q->grace_crew = (u16)(ci + 1); q->grace_person = 0; q->grace_until = s->tick + GRACE;
    for (int k = 0; k < c->count; k++) { person *const m = &s->people[c->member[k]]; m->grace_crew = 0; m->grace_person = (u16)(p + 1); m->grace_until = s->tick + GRACE; }
    if (!c->count) memset(c, 0, sizeof *c);
    else if (c->founder == p) { c->founder = c->member[0]; tell_all(s, ci, CREW_FOUNDER, c->founder); }     /* whoever has been in it longest */
    s->rights_dirty = 1;
}

static void crew_command(sim *s, u32 who, const sim_cmd *cmd) {
    const u32 me = person_of(s, who), b = cmd->b;
    person *const q = of(s, me), *const other = of(s, b);
    if (!q) return;
    crew *const mine = crew_at(s, q->crew);
    const int pause = (u32)s->tick - q->rights < CREW_PAUSE;
    switch (cmd->a) {
    case CREW_CREATE: {
        char name[NAME_SIZE];
        int c = -1;
        if (mine) { sim_message(s, who, "You are in a crew"); return; }
        if (pause) { sim_message(s, who, "Wait a moment"); return; }
        if (sim_name_clean(name, cmd->text, NAME_SIZE) < 3) { sim_message(s, who, "A crew's name has 3 to %d letters", NAME_SIZE - 1); return; }
        for (int i = 0; i < MAX_CREWS; i++) {
            if (!s->crews[i].used) { if (c < 0) c = i; }
            else if (!strcasecmp(s->crews[i].name, name)) { sim_message(s, who, "That name is taken"); return; }
        }
        if (c < 0) { sim_message(s, who, "There are too many crews"); return; }
        s->crews[c] = (crew){ .used = 1, .count = 1, .founder = (u16)me, .member = { (u16)me }, .changed = (u32)s->tick, .since = s->tick };
        memcpy(s->crews[c].name, name, NAME_SIZE);
        q->crew = (u16)(c + 1); q->invite = 0; q->joined = s->tick; q->rights = (u32)s->tick;
        tell(s, me, (u32)c, CREW_FOUNDED, me, name);
        return;
    }
    case CREW_INVITE:
        if (!mine || mine->founder != me) { sim_message(s, who, "Only the founder invites"); return; }
        if (!other || b == me || person_slot(s, b) >= MAX_PLAYERS) { sim_message(s, who, "They are not here"); return; }
        if (other->crew == q->crew) { sim_message(s, who, "Already in your crew"); return; }
        if (mine->count >= CREW_SIZE) { sim_message(s, who, "Your crew is full"); return; }
        if (!other->invite && other->invited && s->tick - other->invited < CREW_PAUSE) { sim_message(s, who, "They were asked a moment ago"); return; }
        if (other->invite && s->tick - other->invited < INVITE && crew_at(s, other->invite)) {
            /* One at a time, and not the same again and again: nobody is buried in invitations */
            if (other->invite != q->crew) sim_message(s, who, "They are thinking about another invitation");
            return;
        }
        other->invite = q->crew; other->invited = s->tick;
        tell(s, b, q->crew - 1u, CREW_INVITED, me, mine->name);
        return;
    case CREW_ACCEPT: {
        crew *const c = crew_at(s, q->invite);
        if (!c || s->tick - q->invited >= INVITE || c->since > q->invited) { q->invite = 0; sim_message(s, who, "No invitation"); return; }
        if (mine) { sim_message(s, who, "Leave your crew first"); return; }
        if (pause) { sim_message(s, who, "Wait a moment"); return; }
        if (c->count >= CREW_SIZE) { sim_message(s, who, "That crew is full"); return; }
        c->member[c->count++] = (u16)me;
        q->crew = q->invite; q->invite = 0; q->joined = s->tick;
        q->rights = c->changed = (u32)s->tick;
        tell_all(s, q->crew - 1u, CREW_JOINED, me);
        return;
    }
    case CREW_DECLINE: q->invite = 0; q->invited = s->tick; return;      /* and nobody asks again at once */
    case CREW_LEAVE:
        if (!mine) return;
        if (pause) { sim_message(s, who, "Wait a moment"); return; }
        part(s, me, CREW_LEFT);
        return;
    case CREW_REMOVE:
        if (!mine || mine->founder != me) { sim_message(s, who, "Only the founder removes somebody"); return; }
        if (!other || b == me || other->crew != q->crew) { sim_message(s, who, "Not in your crew"); return; }
        part(s, b, CREW_REMOVED);
        return;
    case CREW_HAND_OVER: {
        if (!mine) return;
        const person *const founder = &s->people[mine->founder];
        if (mine->founder == me ? !other || b == me || other->crew != q->crew
                                : b != me || player_active(s, founder->slot) || s->tick - founder->seen < FOUNDER_AWAY) { sim_message(s, who, "Only the founder hands the crew over"); return; }
        mine->founder = (u16)b;
        mine->changed = (u32)s->tick;
        tell_all(s, q->crew - 1u, CREW_FOUNDER, b);
        return;
    }
    default: return;
    }
}

/* --- locks, stations, unstuck --- */

static void lock_command(sim *s, u32 who, const sim_cmd *cmd) {
    if (cmd->a >= (u32)s->piece_top || !s->pieces[cmd->a].used || cmd->b >= LOCK_KINDS) return;
    piece *const p = &s->pieces[cmd->a];
    if (p->owner >= MAX_PEOPLE) { sim_message(s, who, "This is nobody's"); return; }
    if (!cmd->trusted && !sim_may(s, who, cmd->a, RIGHT_LOCK)) { sim_message(s, who, "This is not yours"); return; }
    if (!cmd->trusted && !(piece_reach(s, who, cmd->a) < PIECE_REACH)) { sim_message(s, who, "Too far away"); return; }
    if (p->lock == cmd->b) return;
    p->lock = (u8)cmd->b;
    if (p->base < MAX_BASES) s->bases[p->base].changed = (u32)s->tick;
    sim_emit_by(s, who, EV_LOCK, p->pos, cmd->a, (u16)cmd->b, 0);
    if (p->device < MAX_DEVICES && s->devices[p->device].kind == DEVICE_BED && s->devices[p->device].user) bed_lost(s, s->devices[p->device].user - 1u);
}

u32 station_user(const sim *s, u32 dev) {
    if (!s->rules.online || dev >= MAX_DEVICES || !s->devices[dev].used || s->devices[dev].kind == DEVICE_BED) return NOBODY;
    const device *const d = &s->devices[dev];
    if (d->queue[0].count) return d->queue[0].who < MAX_PEOPLE ? d->queue[0].who : NOBODY;
    return d->user && (i32)(d->held - (u32)s->tick) > 0 ? d->user - 1u : NOBODY;
}

int sim_may_open(const sim *s, u32 who, u32 dev) {
    if (!s->rules.online) return 1;
    if (dev >= MAX_DEVICES || !s->devices[dev].used) return 0;
    const u32 at = s->devices[dev].piece, worker = station_user(s, dev);
    if (worker == person_of(s, who) || sim_may(s, who, at, RIGHT_LOCK)) return 1;
    return worker == NOBODY && sim_may(s, who, at, RIGHT_USE);
}

void station_left(sim *s, u32 who) {
    const u32 dev = s->players[who].open_device;
    if (!s->rules.online || dev >= MAX_DEVICES || !s->devices[dev].used || s->devices[dev].kind == DEVICE_BED) return;
    device *const d = &s->devices[dev];
    if (!d->queue[0].count && d->user == person_of(s, who) + 1) d->user = 0;      /* they had their look at what it made */
}

/* A way out of every trap that can be built or locked: to the shore, with all one carries. Not out of a fight, not
 * often, and not at once, so that it is no way home with the loot. */
static void unstuck_ask(sim *s, u32 who) {
    player *const p = &s->players[who];
    const person *const q = of(s, p->person);
    if (!q) return;
    if (s->tick < p->fight_until) { sim_message(s, who, "Not during a fight"); return; }
    if (q->unstuck && s->tick - q->unstuck < UNSTUCK_PAUSE) { sim_message(s, who, "Again in %d minutes", (int)((UNSTUCK_PAUSE - (s->tick - q->unstuck)) / (60 * SIM_HZ)) + 1); return; }
    p->unstuck_at = s->tick + UNSTUCK_WAIT; p->unstuck_pos = p->body.pos; p->unstuck_health = p->life.health;
    sim_message(s, who, "Stand still for %d seconds", UNSTUCK_WAIT / SIM_HZ);
}

static void unstuck_now(sim *s, u32 who) {
    player *const p = &s->players[who];
    person *const q = of(s, p->person);
    p->unstuck_at = 0;
    if (!q || p->life.dead || p->leaving) return;
    if (v3_dist(p->body.pos, p->unstuck_pos) > 1 || p->life.health < p->unstuck_health - 2 || s->tick < p->fight_until) { sim_message(s, who, "You moved or were hurt, and stay where you are"); return; }
    station_left(s, who);
    p->open_container = p->open_device = NONE32;
    p->body = (capsule_state){ .pos = player_shore(s, who), .ground_normal = { 0, 1, 0 }, .ground_body = PHYS_NONE };
    p->fall_speed = 0;
    q->unstuck = s->tick;
    sim_message(s, who, "You are back at the shore");
}

void people_command(sim *s, u32 who, const sim_cmd *cmd) {
    if (!s->rules.online) return;
    switch (cmd->kind) {
    case CMD_LOCK: lock_command(s, who, cmd); break;
    case CMD_CREW: crew_command(s, who, cmd); break;
    case CMD_UNSTUCK: unstuck_ask(s, who); break;
    default: break;
    }
}

/* --- ground --- */

static float flat(vec3 a, vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }

/* Whose ground it is. joining: how many bases a piece there would become part of, two: they are of two people. holder,
 * near: the stranger whose ground it is or whose base is too close, else NOBODY */
typedef struct claims { int joining, two; u32 holder, near; } claims;
static claims ground_of(const sim *s, u32 me, vec3 pos) {
    u32 joined[9], one = NOBODY;
    claims g = { .holder = NOBODY, .near = NOBODY };
    g.joining = base_claims(s, pos, me, CLAIM_PIECES, joined, COUNT(joined), &g.near);
    for (int k = 0; k < g.joining; k++) {
        const u32 h = base_holder(s, joined[k]);
        if (h == NOBODY) continue;
        if (g.holder == NOBODY && h != me && !friends(s, me, h)) g.holder = h;
        g.two |= one != NOBODY && one != h;
        one = h;
    }
    return g;
}

static const char foreign[] = "This is somebody else's ground", too_close[] = "Too close to somebody else's base", two_bases[] = "Two people's bases would grow into one";

const char *console_problem(const sim *s, u32 who, vec3 pos, u32 *owner) {
    const u32 me = *owner = person_of(s, who);
    if (!s->rules.online || me >= MAX_PEOPLE) return 0;
    const claims g = ground_of(s, me, pos);
    if (g.holder != NOBODY) *owner = g.holder;
    return g.two ? two_bases : 0;
}

const char *claim_named(const sim *s, u32 who, vec3 pos, const char *why, char *text, size_t size) {
    const u32 me = person_of(s, who);
    if (!why || !s->rules.online || me >= MAX_PEOPLE) return why;
    const claims g = ground_of(s, me, pos);
    const int here = !strcmp(why, foreign);
    const u32 h = here ? g.holder : !strcmp(why, too_close) ? g.near : NOBODY;
    if (h >= MAX_PEOPLE || !s->people[h].name[0]) return why;
    snprintf(text, size, here ? "This is %s's ground" : "Too close to %s's base", s->people[h].name);
    return text;
}

const char *claim_problem(const sim *s, u32 who, vec3 pos, int def) {
    const u32 me = person_of(s, who);
    if (!s->rules.online || me >= MAX_PEOPLE) return 0;
    const world_layout *const w = s->layout;
    if (w->poi_count > 0 && flat(pos, w->pois[0].pos) < START_CLEAR) return "Nothing is built where people arrive";
    if (w->poi_count > 1 && flat(pos, w->pois[1].pos) < maxf(w->pois[1].radius, 30) + 10) return "Nothing is built at the climate station";
    const claims g = ground_of(s, me, pos);
    if (g.holder != NOBODY) return foreign;
    if (g.two) return two_bases;
    if (g.near != NOBODY) return too_close;
    const person *const q = &s->people[me];
    if (!g.joining) {
        int held = 0;
        for (int b = 0; b < s->base_top; b++) held += s->bases[b].used && s->bases[b].holder == me + 1;
        if (held >= OWN_BASES) return "You hold too many bases";
    }
    /* The last quarter of the world's room is for those who have built little */
    if (q->pieces >= OWN_PIECES || (s->piece_top >= MAX_PIECES / 4 * 3 && q->pieces >= OWN_PIECES / 8)) return "You have built as much as one may";
    if (def >= 0 && def < s->c->piece_count && s->c->pieces[def].device != DEVICE_NONE &&
        (q->devices >= OWN_DEVICES || (s->device_top >= MAX_DEVICES / 4 * 3 && q->devices >= OWN_DEVICES / 8))) return "You have as many machines as one may";
    return 0;
}

/* --- every tick --- */

static void decay(sim *s) {
    const u64 span = (u64)s->rules.decay * DAY_TICKS;
    if (s->tick % 3600 == 0)
        for (int i = 0; i < s->people_top; i++) {
            person *const q = &s->people[i];
            if (!q->used || q->gone || player_active(s, q->slot) || !q->pieces || s->tick - q->seen < span) continue;
            const crew *const c = crew_at(s, q->crew);
            int kept = 0;                        /* somebody of their crew still comes */
            for (int k = 0; c && k < c->count && !kept; k++) kept = player_active(s, s->people[c->member[k]].slot) || s->tick - s->people[c->member[k]].seen < span;
            if (kept) continue;
            q->gone = 1;
            ruin(s, (u32)i);
        }
    /* Ruins fall apart within a day */
    const u32 step = MAX_PIECES / RUIN_ROUND;
    for (u32 n = 0, i = (u32)(s->tick % RUIN_ROUND) * step; n < step && i < (u32)s->piece_top; n++, i++) {
        const piece *const p = &s->pieces[i];
        if (p->used && p->owner == NOBODY && p->base < MAX_BASES) piece_wear(s, i, (float)RUIN_ROUND / (float)DAY_TICKS);
    }
}

void people_tick(sim *s) {
    if (!s->rules.online) return;
    for (u32 who = 0; who < (u32)s->player_top; who++) {
        player *const p = &s->players[who];
        if (!p->used || !p->online) continue;
        if (p->leaving && s->tick >= p->vanish_at) { sim_player_leave(s, who); continue; }
        if (p->unstuck_at && s->tick >= p->unstuck_at) unstuck_now(s, who);
    }
    if (s->rules.decay) decay(s);
    if (s->rights_dirty) sweep(s);
}
