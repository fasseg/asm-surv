/* Save files: a header, then chunks of { tag, size, crc, payload }, little endian.
 * Indices into content are saved as they are, next to a table of the ids they stood for, and translated by id when loading.
 * One xfer_* function per struct both writes and reads, so the two can't drift apart.
 * Version 4 adds how a player looks and what they are seen doing: older ones get the look of their key and stand up.
 * Version 3 has one chunk per person: everybody who was ever here, in the world or away, with what is theirs; and the
 * crews, the locks, who holds which base. Version 2 had one chunk per player slot and no more people than slots: there
 * the slot is the person. Version 1 knew one player: it loads as player 0 of a single-player game.
 * The file holds sim.secret and the state of the dice: it is the host's, never a client's. */
#include "sim/sim.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#define link unistd_link /* sim.h has a type of that name, linkat() does the same */
#include <unistd.h>
#undef link

enum { SAVE_MAGIC = 0x56525341 /* "ASRV" */, SAVE_VERSION = 6, HEADER_SIZE = 8, CHUNK_HEAD = 12, MAX_FILE = 64 << 20, BACKUPS = 3 };
#define TAG(a, b, c, d) ((u32)(a) | (u32)(b) << 8 | (u32)(c) << 16 | (u32)(d) << 24)
/* CH_PLAYER and CH_KNOWN are version 1 only. CH_PLAYERS stands for the player chunks of version 2, CH_PEOPLE for those of
 * version 3: one per player or person */
enum chunk { CH_HEAD, CH_IDS, CH_WORLD, CH_PLAYER, CH_KNOWN, CH_PLAYERS, CH_PEOPLE, CH_CREWS, CH_BASES, CH_PIECES, CH_DEVICES, CH_LINKS, CH_CONTAINERS, CH_NODES, CH_CREATURES, CH_DROPS, CH_PROJECTILES, CH_ROOMS, CH_END, CH_COUNT };
static const u32 chunk_tags[CH_COUNT] = { TAG('H','E','A','D'), TAG('I','D','S',' '), TAG('W','R','L','D'), TAG('P','L','Y','R'), TAG('K','N','O','W'), TAG('P','L','R','2'), TAG('P','E','R','S'), TAG('C','R','E','W'), TAG('B','A','S','E'),
    TAG('P','I','E','C'), TAG('D','E','V','I'), TAG('L','I','N','K'), TAG('C','O','N','T'), TAG('N','O','D','E'), TAG('C','R','E','A'), TAG('D','R','O','P'), TAG('P','R','O','J'), TAG('R','O','O','M'), TAG('E','N','D',' ') };
static int chunk_in(enum chunk c, u32 version) {
    return c == CH_PLAYER || c == CH_KNOWN ? version == 1 : c == CH_PLAYERS ? version == 2 : c == CH_PEOPLE || c == CH_CREWS ? version >= 3 : c == CH_BASES ? version >= 2 : 1;
}
static int many(enum chunk c) { return c == CH_PLAYERS || c == CH_PEOPLE; }

typedef enum table { T_ITEM, T_MATERIAL, T_RECIPE, T_RESEARCH, T_PIECE, T_CREATURE, T_NODE, T_COUNT } table;
static const char *const table_names[T_COUNT] = { "item", "material", "recipe", "research", "piece", "creature", "node" };
enum { MAX_IDS = 512 };
typedef struct id_map { int count; u16 to[MAX_IDS]; u8 told[MAX_IDS]; char name[MAX_IDS][40]; } id_map;
typedef struct id_maps { id_map t[T_COUNT]; } id_maps;

typedef struct io {
    u8 *data; size_t at, size;     /* size: capacity when writing */
    int writing, bad;
    u32 version;                   /* of the file being read; SAVE_VERSION when writing */
    id_maps *maps;                 /* reading only */
    size_t chunk;                  /* start of the chunk being written */
} io;

/* --- raw values --- */

static void raw(io *f, void *v, size_t n) {
    if (f->bad) return;
    if (f->size - f->at < n) {
        if (!f->writing) { f->bad = 1; memset(v, 0, n); return; }
        const size_t size = (f->size + n) * 2;
        u8 *const data = realloc(f->data, size);
        if (!data) { f->bad = 1; return; }
        f->data = data;
        f->size = size;
    }
    if (f->writing) memcpy(f->data + f->at, v, n); else memcpy(v, f->data + f->at, n);
    f->at += n;
}
#define X(field) raw(f, &(field), sizeof(field))

static void number(io *f, float *v) {
    raw(f, v, sizeof *v);
    if (!f->writing && !(fabsf(*v) < 1e9f)) *v = 0; /* also catches NaN */
}
#define F(field) number(f, &(field))
static void vector(io *f, vec3 *v) { F(v->x); F(v->y); F(v->z); }
static void position(io *f, vec3 *v) {
    vector(f, v);
    if (f->writing) return;
    v->x = clampf(v->x, -2 * WORLD_HALF, 2 * WORLD_HALF);
    v->y = clampf(v->y, -WORLD_HALF, 2 * WORLD_HALF);
    v->z = clampf(v->z, -2 * WORLD_HALF, 2 * WORLD_HALF);
}
/* A value that must stay below limit. Unlike a missing id this can only mean a damaged file */
static void below(io *f, u32 v, u32 limit) { if (!f->writing && v >= limit) f->bad = 1; }
static void index_or_none(io *f, u32 *v, u32 limit) { X(*v); if (*v != NONE32) below(f, *v, limit); }
/* Who owns what is a player slot up to version 2 and a person since */
static u32 owners(const io *f) { return f->version >= 3 ? MAX_PEOPLE : MAX_PLAYERS; }
/* A person + 1, or 0 for nobody: version 3 */
static void person_ref(io *f, u16 *v) {
    if (f->version < 3) { if (!f->writing) *v = 0; return; }
    X(*v); below(f, *v, MAX_PEOPLE + 1);
}
/* A 16-bit index that version 1 did not have yet: there it gets `old` */
static void added16(io *f, u16 *v, u32 limit, u16 old) {
    if (f->version < 2) { if (!f->writing) *v = old; return; }
    X(*v);
    if (*v != NONE16) below(f, *v, limit);
}

/* An index into content. Reads NONE16 when the id is gone. */
static void content_id(io *f, table t, u16 *v) {
    X(*v);
    if (f->writing || *v == NONE16 || f->bad) return;
    id_map *const m = &f->maps->t[t];
    if (*v >= m->count) { f->bad = 1; *v = NONE16; return; }
    if (m->to[*v] == NONE16 && !m->told[*v]) { m->told[*v] = 1; log_msg("save: %s '%s' no longer exists, dropped", table_names[t], m->name[*v]); }
    *v = m->to[*v];
}
static void material_id(io *f, u8 *v) {
    u16 wide = *v == 0xff ? NONE16 : *v;
    content_id(f, T_MATERIAL, &wide);
    *v = wide == NONE16 ? 0xff : (u8)wide;
}

/* --- structs --- */

static void xfer_stack(io *f, item_stack *s) {
    u16 item = stack_empty(s) ? NONE16 : s->item;
    u8 empty = item == NONE16;
    X(empty);
    if (empty) { if (!f->writing) *s = EMPTY_STACK; return; }
    content_id(f, T_ITEM, &item);
    X(s->count); X(s->durability); X(s->charge); X(s->quality); material_id(f, &s->material); X(s->flags); X(s->pad);
    for (int i = 0; i < STACK_PARTS; i++) {
        content_id(f, T_ITEM, &s->parts[i].item);
        material_id(f, &s->parts[i].material);
        X(s->parts[i].quality);
        if (!f->writing && s->parts[i].item == NONE16) s->parts[i] = (part_ref){ NONE16, 0xff, 0 };
    }
    if (f->writing) return;
    s->item = item;
    if (stack_empty(s)) *s = EMPTY_STACK;
}

static void xfer_body(io *f, capsule_state *b) {
    position(f, &b->pos); vector(f, &b->vel); X(b->grounded); X(b->touching_wall); vector(f, &b->ground_normal);
    if (!f->writing) b->ground_body = PHYS_NONE;
}

/* Works for the player's and the devices' queues, which are separate anonymous structs. Entries follow each other without gaps. */
#define XFER_QUEUE(queue, more) do { \
    u8 count_ = 0; \
    while (count_ < QUEUE_LEN && (queue)[count_].count) count_++; \
    X(count_); below(f, count_, QUEUE_LEN + 1); \
    int kept_ = 0; \
    for (int q_ = 0; q_ < count_ && !f->bad; q_++) { \
        typeof((queue)[0]) e_ = (queue)[q_]; \
        content_id(f, T_RECIPE, &e_.recipe); X(e_.count); \
        for (int k_ = 0; k_ < 6; k_++) xfer_stack(f, &e_.inputs[k_]); \
        more \
        if (!f->writing && e_.recipe != NONE16 && e_.count) (queue)[kept_++] = e_; \
    } \
} while (0)

static void xfer_marks(io *f, table t, u8 *marks, u32 limit);

static void xfer_stats(io *f, sim_stats *t) { X(t->kills); X(t->crafted); X(t->built); X(t->harvested); X(t->deaths); X(t->raids_survived); F(t->distance); }

/* Somebody with nothing, for the file to fill in */
static void player_blank(player *p) {
    memset(p, 0, sizeof *p);
    p->used = 1;
    p->bed_piece = p->open_container = p->open_device = NONE32;
    p->body.ground_body = PHYS_NONE;
    p->target = (sim_target){ .kind = BODY_NONE, .index = NONE32 };
    for (int i = 0; i < BAG_SLOTS; i++) p->bag[i] = EMPTY_STACK;
    for (int i = 0; i < WEAR_COUNT; i++) p->worn[i] = EMPTY_STACK;
    for (int q = 0; q < QUEUE_LEN; q++) for (int k = 0; k < 6; k++) p->craft[q].inputs[k] = EMPTY_STACK;
}

static void xfer_player(io *f, player *p) {
    survival *const l = &p->life;
    xfer_body(f, &p->body); F(p->yaw); F(p->pitch);
    F(l->health); F(l->stamina); F(l->food); F(l->water); F(l->body_temp); F(l->wetness); F(l->toxicity); F(l->radiation); F(l->bleeding); F(l->infection);
    X(l->fracture); X(l->sheltered); X(l->dead); X(l->sleeping);
    F(l->air_temp); F(l->armor); F(l->insulation_cold); F(l->insulation_heat);
    for (int i = 0; i < BAG_SLOTS; i++) xfer_stack(f, &p->bag[i]);
    for (int i = 0; i < WEAR_COUNT; i++) xfer_stack(f, &p->worn[i]);
    X(p->hotbar); below(f, p->hotbar, HOTBAR); X(p->crouching); X(p->sprinting); X(p->in_water);
    F(p->swing); F(p->reload); F(p->draw); F(p->recoil_pitch); F(p->recoil_yaw);
    for (int i = 0; i < SKILL_COUNT; i++) F(p->skill[i]);
    position(f, &p->spawn); index_or_none(f, &p->bed_piece, MAX_PIECES);
    XFER_QUEUE(p->craft, F(e_.progress););
    F(p->carry_weight); F(p->carry_max); F(p->fall_speed);
}

/* Who it is, and everything that is theirs alone */
static void xfer_whole_player(io *f, player *p) {
    X(p->online); below(f, p->online, 2); raw(f, p->id, sizeof p->id);
    xfer_player(f, p);
    index_or_none(f, &p->open_container, MAX_CONTAINERS); index_or_none(f, &p->open_device, MAX_DEVICES);
    X(p->insight);
    X(p->cheats.god); X(p->cheats.noclip); X(p->cheats.build_free); X(p->cheats.craft_free);
    xfer_stats(f, &p->stats);
    xfer_marks(f, T_RESEARCH, p->known, MAX_RESEARCH); xfer_marks(f, T_ITEM, p->studied, MAX_ITEMS);
}

/* New with version 4 */
static void xfer_show(io *f, player *p) {
    X(p->look); X(p->doing); below(f, p->doing, DOING_COUNT); X(p->doing_arg); below(f, p->doing_arg, 8);
    X(p->hits); X(p->hit_from); below(f, p->hit_from, 4); X(p->doing_since); X(p->doing_until);
    X(p->seat); below(f, p->seat, MAX_PIECES + 1); F(p->seat_yaw); position(f, &p->stood); X(p->seat_pause);
}

/* One player of a version 2 file: the slot and what is in it. */
static void xfer_player2(io *f, sim *s, u32 *slot) {
    X(*slot); below(f, *slot, MAX_PLAYERS);
    if (f->bad) return;
    player *const p = &s->players[*slot];
    if (!f->writing) player_blank(p);
    xfer_whole_player(f, p);
}

/* One person of a version 3 file: the record, and what is theirs in their slot or, for whoever has none, in the record. */
static void xfer_person(io *f, sim *s, u32 *index) {
    X(*index); below(f, *index, MAX_PEOPLE);
    if (f->bad) return;
    person *const q = &s->people[*index];
    if (!f->writing) { memset(q, 0, sizeof *q); q->used = 1; }
    X(q->gone); below(f, q->gone, 2); X(q->slot); if (q->slot != NOBODY) below(f, q->slot, MAX_PLAYERS);
    raw(f, q->name, sizeof q->name);
    X(q->crew); below(f, q->crew, MAX_CREWS + 1); X(q->invite); below(f, q->invite, MAX_CREWS + 1);
    X(q->grace_crew); below(f, q->grace_crew, MAX_CREWS + 1); X(q->grace_person); below(f, q->grace_person, MAX_PEOPLE + 1);
    X(q->rights); X(q->seen); X(q->played); X(q->joined); X(q->invited); X(q->grace_until); X(q->unstuck);
    if (f->bad) return;
    player *const p = q->slot < MAX_PLAYERS ? &s->players[q->slot] : &q->saved;
    if (!f->writing) {
        if (q->slot < MAX_PLAYERS && p->used) { f->bad = 1; return; }       /* two people in one slot */
        player_blank(p);
        p->person = (u16)*index;
    }
    xfer_whole_player(f, p);
    X(p->leaving); below(f, p->leaving, 2); X(p->vanish_at); X(p->fight_until); X(p->since); X(p->unstuck_at); position(f, &p->unstuck_pos); F(p->unstuck_health);
    if (f->version >= 4) xfer_show(f, p);
    if (f->writing || f->at < f->size) X(p->caves_seen);         /* new with version 6: files of before end here, and know no caves */
}

static void xfer_crew(io *f, crew *c) {
    X(c->count); below(f, c->count, CREW_SIZE + 1); X(c->founder); below(f, c->founder, MAX_PEOPLE);
    for (int i = 0; i < CREW_SIZE; i++) { X(c->member[i]); below(f, c->member[i], MAX_PEOPLE); }
    raw(f, c->name, sizeof c->name); X(c->changed); X(c->since);
    c->used = 1;
}

static void xfer_weather(io *f, weather *w) {
    X(w->kind); X(w->next); X(w->season); X(w->map);        /* map: a spare byte before version 5, read_state sets it */
    below(f, w->kind, WEATHER_KIND_COUNT); below(f, w->next, WEATHER_KIND_COUNT); below(f, w->season, SEASON_COUNT);
    F(w->intensity); F(w->remaining); F(w->wind); F(w->wind_yaw); F(w->cloud); F(w->rain); F(w->snow); F(w->dust); F(w->acid); F(w->flood);
}

/* Version 1: one player, whose things lay about in the world's own state. */
static void read_world1(io *f, sim *s) {
    player *const p = &s->players[0];
    base_state *const b = &s->bases[0];
    u8 pad[2];
    X(s->rng.state);
    xfer_weather(f, &s->weather);
    index_or_none(f, &p->open_container, MAX_CONTAINERS); index_or_none(f, &p->open_device, MAX_DEVICES);
    X(p->insight); X(s->climate_stage); below(f, s->climate_stage, 6);
    F(b->heat); F(b->timer); X(b->raid);
    b->who = b->raid ? 0 : NOBODY;
    X(p->cheats.god); X(p->cheats.noclip); X(p->cheats.build_free); X(p->cheats.craft_free); X(s->cheats.no_ai); X(s->cheats.no_weather); X(pad);
    xfer_stats(f, &p->stats);
    s->secret = s->seed;                         /* as it always was for these games */
}

static void xfer_world(io *f, sim *s) {
    if (f->version < 2) { read_world1(f, s); return; }
    X(s->rng.state); X(s->secret);
    xfer_weather(f, &s->weather);
    X(s->climate_stage); below(f, s->climate_stage, 6);
    X(s->rules.online); X(s->rules.pvp); X(s->rules.raze); X(s->rules.decay);       /* decay: a spare byte before version 3 */
    below(f, s->rules.online, 2); below(f, s->rules.pvp, 2); below(f, s->rules.raze, 2);
    if (f->version < 3) s->rules.decay = 0;
    X(s->cheats.no_ai); X(s->cheats.no_weather); X(s->cheats.pad);
    for (int i = 0; i < 5 && f->version >= 3; i++) { person_ref(f, &s->climate_by[i].person); raw(f, s->climate_by[i].name, sizeof s->climate_by[i].name); X(s->climate_by[i].tick); }
}

static void xfer_base(io *f, base_state *b) {
    X(b->raid); X(b->who); if (b->who != NOBODY) below(f, b->who, MAX_PLAYERS);
    F(b->heat); F(b->timer); position(f, &b->pos);
    person_ref(f, &b->holder); if (f->version >= 3) X(b->changed);
    b->used = 1;                                 /* how many pieces it has is counted again from the pieces */
}

static void xfer_piece(io *f, piece *p) {
    content_id(f, T_PIECE, &p->def); X(p->open); X(p->on); X(p->room_sides);
    X(p->device); if (p->device != NONE16) below(f, p->device, MAX_DEVICES);
    position(f, &p->pos); F(p->yaw); F(p->hp); F(p->stability);
    added16(f, &p->owner, owners(f), 0); added16(f, &p->base, MAX_BASES, NONE16);
    if (f->version >= 3) { X(p->lock); below(f, p->lock, LOCK_KINDS); }
    p->used = p->def != NONE16;
}

static int filters_items(int kind) { return kind == DEVICE_CONVEYOR || kind == DEVICE_SORTER || kind == DEVICE_FARM_PLOT; }

static void xfer_device(io *f, device *d) {
    X(d->kind); below(f, d->kind, DEVICE_COUNT); X(d->active); X(d->starved);
    X(d->piece); below(f, d->piece, MAX_PIECES);
    X(d->container); if (d->container != NONE16) below(f, d->container, MAX_CONTAINERS);
    X(d->power_net); X(d->water_net);
    if (d->power_net != NONE16) below(f, d->power_net, MAX_DEVICES);
    if (d->water_net != NONE16) below(f, d->water_net, MAX_DEVICES);
    if (filters_items(d->kind)) content_id(f, T_ITEM, &d->filter); else X(d->filter);
    F(d->stored); F(d->water_stored); F(d->temperature); F(d->fuel); F(d->satisfied);
    XFER_QUEUE(d->queue, added16(f, &e_.who, owners(f), 0););
    F(d->progress); F(d->timer); F(d->aim_yaw); F(d->aim_pitch);
    X(d->target);                                /* a creature, or since version 3 a player a turret is turned on */
    if (d->target != NONE32) below(f, d->target - (f->version >= 3 && d->target >= TURRET_AT_PLAYER ? TURRET_AT_PLAYER : 0), d->target >= TURRET_AT_PLAYER ? MAX_PLAYERS : MAX_CREATURES);
    person_ref(f, &d->user); if (f->version >= 3) X(d->held);
    d->used = 1;
}

static void xfer_container(io *f, container *c) {
    X(c->slots); below(f, c->slots, CONTAINER_SLOTS + 1); X(c->looted); X(c->kind); below(f, c->kind, 3);
    X(c->owner); if (c->kind != 1) { if (c->owner != NONE32) below(f, c->owner, c->kind ? MAX_CREATURES : MAX_PIECES); }
    if (c->kind == 2) { position(f, &c->pos); added16(f, &c->player, owners(f), 0); }
    u8 count = 0;
    if (f->bad) return;
    for (int i = 0; i < c->slots; i++) count += !stack_empty(&c->slot[i]);
    X(count); below(f, count, CONTAINER_SLOTS + 1);
    for (int i = 0, at = 0; i < count && !f->bad; i++, at++) {
        if (f->writing) while (stack_empty(&c->slot[at])) at++;
        u8 slot = (u8)at;
        X(slot); below(f, slot, CONTAINER_SLOTS);
        if (f->bad) return;
        xfer_stack(f, &c->slot[slot]);
        at = slot;
    }
    c->used = 1;
}

static void xfer_creature(io *f, creature *c) {
    X(c->mode); below(f, c->mode, CM_DEAD + 1); X(c->raid); X(c->anim); below(f, c->anim, 6);
    content_id(f, T_CREATURE, &c->def); X(c->group);
    xfer_body(f, &c->body); F(c->yaw); F(c->target_yaw);
    F(c->hp); F(c->timer); F(c->attack_timer); F(c->anim_time); F(c->stun); F(c->burn);
    position(f, &c->goal); position(f, &c->home); index_or_none(f, &c->target_piece, MAX_PIECES);
    added16(f, &c->target, MAX_PLAYERS, 0); added16(f, &c->base, MAX_BASES, c->raid ? 0 : NOBODY);
    c->used = c->def != NONE16;
}

static void xfer_drop(io *f, drop *d) {
    xfer_stack(f, &d->stack); position(f, &d->pos); vector(f, &d->vel); F(d->age);
    person_ref(f, &d->from);
    d->used = 1;
}

static void xfer_projectile(io *f, projectile *p) {
    X(p->from_player); X(p->damage_type); below(f, p->damage_type, DMG_COUNT); X(p->kind); below(f, p->kind, PROJ_FIRE + 1);
    position(f, &p->pos); vector(f, &p->vel); F(p->damage); F(p->penetration); F(p->blast); F(p->life); F(p->gravity);
    content_id(f, T_ITEM, &p->item);
    X(p->owner);                                 /* version 1 had padding here */
    if (f->version < 2) p->owner = p->from_player ? 0 : NOBODY;
    else if (p->owner != NOBODY) below(f, p->owner, owners(f));
    xfer_stack(f, &p->thrown);
    p->used = 1;
}

static void xfer_room(io *f, room *r) {
    X(r->airtight); X(r->heated); X(r->cells); vector(f, &r->min); vector(f, &r->max); F(r->temperature); F(r->clean);
    r->used = 1;
}

/* A slot array: the number of used slots, then index and contents of each */
#define XFER_SLOTS(array, limit, function) do { \
    u32 count_ = 0; \
    if (f->writing) for (u32 i_ = 0; i_ < (u32)(limit); i_++) count_ += (array)[i_].used != 0; \
    X(count_); below(f, count_, COUNT(array) + 1); \
    for (u32 n_ = 0, i_ = 0; n_ < count_ && !f->bad; n_++, i_++) { \
        if (f->writing) while (!(array)[i_].used) i_++; \
        X(i_); below(f, i_, COUNT(array)); \
        if (f->bad) break; \
        function(f, &(array)[i_]); \
    } \
} while (0)

static void xfer_link(io *f, link *l) {
    X(l->kind); below(f, l->kind, LINK_ITEM + 1); X(l->a); X(l->b); below(f, l->a, MAX_DEVICES); below(f, l->b, MAX_DEVICES);
    l->used = 1;
}

/* What has been learned and studied, as pairs of id and value */
static void xfer_marks(io *f, table t, u8 *marks, u32 limit) {
    u32 count = 0;
    if (f->writing) for (u32 i = 0; i < limit; i++) count += marks[i] != 0;
    X(count); below(f, count, limit + 1);
    for (u32 n = 0, i = 0; n < count && !f->bad; n++, i++) {
        if (f->writing) while (!marks[i]) i++;
        u16 id = (u16)i;
        u8 value = f->writing ? marks[i] : 0;
        content_id(f, t, &id); X(value); below(f, value, 3);
        if (!f->writing && id != NONE16 && !f->bad) marks[id] = value;
    }
}

/* --- nature: only what differs from an untouched node --- */

static float fresh_hp(const sim *s, int i) { const node_spawn *const n = &s->layout->nodes[i]; return maxf(s->c->nodes[n->type].hp * n->scale, 0.1f); }
static int touched(const sim *s, int i) { const node_state *const n = &s->nodes[i]; return n->gone || n->respawn != 0 || n->hp != fresh_hp(s, i); }

static void write_nodes(io *f, sim *s) {
    u32 count = 0;
    for (int i = 0; i < s->layout->node_count; i++) count += (u32)touched(s, i);
    X(count);
    for (int i = 0; i < s->layout->node_count; i++) {
        if (!touched(s, i)) continue;
        node_spawn *const at = &s->layout->nodes[i];
        X(i); X(at->type); X(at->pos.x); X(at->pos.z); X(s->nodes[i].hp); X(s->nodes[i].respawn); X(s->nodes[i].gone);
    }
    /* How many nodes this world had: what a later version grows behind them is new to whatever was built here */
    u32 known = (u32)s->layout->node_count;
    X(known);
}

static int same_place(const node_spawn *n, u16 type, float x, float z) { return n->type == type && fabsf(n->pos.x - x) < 0.05f && fabsf(n->pos.z - z) < 0.05f; }

static void read_nodes(io *f, sim *s) {
    const world_layout *const w = s->layout;
    u32 count = 0;
    int lost = 0;
    X(count); below(f, count, MAX_NODES + 1);
    for (u32 n = 0; n < count && !f->bad; n++) {
        int i = 0;
        u16 type = NONE16;
        float x = 0, z = 0;
        node_state state = { .body = PHYS_NONE };
        X(i); below(f, (u32)i, MAX_NODES); content_id(f, T_NODE, &type); F(x); F(z); F(state.hp); F(state.respawn); X(state.gone); below(f, state.gone, NODE_CLEARED + 1);
        if (f->bad) return;
        /* New node kinds shift the list, the place still tells which one it was */
        if (i >= w->node_count || !same_place(&w->nodes[i], type, x, z)) for (i = 0; i < w->node_count && !same_place(&w->nodes[i], type, x, z); i++) {}
        if (i < w->node_count) s->nodes[i] = state; else lost++;
    }
    if (lost) log_msg("save: %d changed trees and rocks are not in this world any more", lost);
    /* Files from before the woods were trees end here: they knew the nodes in front of those */
    u32 known = (u32)(w->node_count - w->wood_count - w->cave_nodes);
    if (f->version >= 4 && f->at < f->size) { X(known); below(f, known, MAX_NODES + 1); }
    s->nodes_known = mini((int)known, w->node_count);
}

/* --- ids --- */

static const char *id_at(const content *c, table t, int i) {
    switch (t) {
    case T_ITEM: return c->items[i].id;
    case T_MATERIAL: return c->materials[i].id;
    case T_RECIPE: return c->recipes[i].id;
    case T_RESEARCH: return c->research[i].id;
    case T_PIECE: return c->pieces[i].id;
    case T_CREATURE: return c->creatures[i].id;
    default: return c->nodes[i].id;
    }
}
static int id_count(const content *c, table t) {
    const int n[T_COUNT] = { c->item_count, c->material_count, c->recipe_count, c->research_count, c->piece_count, c->creature_count, c->node_count };
    return n[t];
}
static u64 content_hash(const content *c) {
    u64 h = 1;
    for (table t = 0; t < T_COUNT; t++) for (int i = 0; i < id_count(c, t); i++) { const char *const id = id_at(c, t, i); h = hash_bytes(id, strlen(id) + 1, h + t); }
    return h;
}

static void write_ids(io *f, const content *c) {
    for (table t = 0; t < T_COUNT; t++) {
        u16 count = (u16)id_count(c, t);
        X(count);
        for (int i = 0; i < count; i++) {
            const char *const id = id_at(c, t, i);
            u8 n = (u8)strnlen(id, 39);
            X(n); raw(f, (void *)id, n);
        }
    }
}

static void read_ids(io *f, const content *c) {
    for (table t = 0; t < T_COUNT; t++) {
        id_map *const m = &f->maps->t[t];
        u16 count = 0;
        X(count); below(f, count, MAX_IDS + 1);
        const int now = id_count(c, t);
        for (int i = 0; i < count && !f->bad; i++) {
            u8 n = 0;
            X(n); below(f, n, 40);
            if (f->bad) return;
            raw(f, m->name[i], n);
            m->name[i][n] = 0;
            for (int k = 0; k < n; k++) if (m->name[i][k] < ' ' || m->name[i][k] > '~') m->name[i][k] = '?'; /* it may get printed */
            int k = i;
            if (k >= now || strcmp(id_at(c, t, k), m->name[i])) for (k = 0; k < now && strcmp(id_at(c, t, k), m->name[i]); k++) {}
            m->to[i] = k < now ? (u16)k : NONE16;
        }
        m->count = count;
    }
}

/* --- chunks --- */

static u32 crc32(const u8 *data, size_t n) {
    static u32 table_[256];
    if (!table_[1]) for (u32 i = 0; i < 256; i++) { u32 v = i; for (int k = 0; k < 8; k++) v = v >> 1 ^ (v & 1 ? 0xedb88320u : 0); table_[i] = v; }
    u32 crc = ~0u;
    while (n--) crc = crc >> 8 ^ table_[(crc ^ *data++) & 0xff];
    return ~crc;
}

/* map: a world_map, with version 5. Worlds of before are the one map there was. gen: with version 6, and 0 before */
typedef struct head { u64 seed, tick, content; double time; u32 map, gen; } head;
enum { HEAD_OLD = 32, HEAD_BYTES = 40 };       /* in the file, before version 5 and now */
static u32 head_bytes(u32 version) { return version >= 6 ? HEAD_BYTES : version == 5 ? 36 : HEAD_OLD; }

static void xfer_head(io *f, head *h) {
    X(h->seed); X(h->tick); X(h->content); X(h->time);
    if (f->version >= 5) { X(h->map); below(f, h->map, MAP_COUNT); }
    else h->map = MAP_REGION;
    if (f->version >= 6) { X(h->gen); below(f, h->gen, WORLD_GEN + 1); }
    else h->gen = 0;
    if (!f->writing && !(h->time >= 0 && h->time < 1e9)) f->bad = 1;
}

static void xfer_containers(io *f, sim *s, u32 *loot) {
    X(*loot); below(f, *loot, MAX_LOOT + 1);
    XFER_SLOTS(s->containers, s->container_top, xfer_container);
}

static void xfer_chunk(io *f, sim *s, enum chunk c, head *h, u32 *loot) {
    switch (c) {
    case CH_HEAD: xfer_head(f, h); break;
    case CH_IDS: if (f->writing) write_ids(f, s->c); else read_ids(f, s->c); break;
    case CH_WORLD: xfer_world(f, s); break;
    case CH_PLAYER: xfer_player(f, &s->players[0]); break;
    case CH_KNOWN: xfer_marks(f, T_RESEARCH, s->players[0].known, MAX_RESEARCH); xfer_marks(f, T_ITEM, s->players[0].studied, MAX_ITEMS); break;
    case CH_CREWS: XFER_SLOTS(s->crews, MAX_CREWS, xfer_crew); break;
    case CH_BASES: XFER_SLOTS(s->bases, MAX_BASES, xfer_base); break;
    case CH_PIECES: XFER_SLOTS(s->pieces, s->piece_top, xfer_piece); break;
    case CH_DEVICES: XFER_SLOTS(s->devices, s->device_top, xfer_device); break;
    case CH_LINKS: XFER_SLOTS(s->links, s->link_top, xfer_link); break;
    case CH_CONTAINERS: xfer_containers(f, s, loot); break;
    case CH_NODES: if (f->writing) write_nodes(f, s); else read_nodes(f, s); break;
    case CH_CREATURES: XFER_SLOTS(s->creatures, MAX_CREATURES, xfer_creature); break;
    case CH_DROPS: XFER_SLOTS(s->drops, MAX_DROPS, xfer_drop); break;
    case CH_PROJECTILES: XFER_SLOTS(s->projectiles, MAX_PROJECTILES, xfer_projectile); break;
    case CH_ROOMS: X(s->room_count); below(f, (u32)s->room_count, MAX_ROOMS + 1); XFER_SLOTS(s->rooms, s->room_count, xfer_room); break;
    default: break;
    }
}

/* --- saving --- */

static int write_file(const char *path, const u8 *data, size_t size) {
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    while (size) {
        const ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { close(fd); return -1; }
        data += n;
        size -= (size_t)n;
    }
    const int bad = fsync(fd);
    return close(fd) || bad ? -1 : 0;
}

static void sync_directory(const char *path) {
    char dir[4096];
    snprintf(dir, sizeof dir, "%s", path);
    char *const slash = strrchr(dir, '/');
    if (!slash) strcpy(dir, "."); else slash[slash == dir] = 0;
    const int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    fsync(fd);
    close(fd);
}

int sim_save(const sim *s, const char *path) {
    char temp[4096], from[4096], to[4096];
    if (strlen(path) + 8 > sizeof temp) return -1;
    io file = { .writing = 1, .version = SAVE_VERSION }, *const f = &file;
    u32 magic = SAVE_MAGIC, version = SAVE_VERSION, loot = (u32)s->layout->loot_count;
    head h = { s->seed, s->tick, content_hash(s->c), s->time, s->weather.map, s->gen };    /* a copy to save from has no ground to ask */
    X(magic); X(version);
    for (enum chunk c = 0; c < CH_COUNT; c++) {
        if (!chunk_in(c, SAVE_VERSION)) continue;
        /* One chunk each, but for the people: one per person, so that one of them can be read or dropped alone */
        for (u32 who = 0; who < (c == CH_PEOPLE ? (u32)s->people_top : 1) && !f->bad; who++) {
            if (c == CH_PEOPLE && !s->people[who].used) continue;
            u32 tag = chunk_tags[c], zero = 0, index = who;
            f->chunk = f->at;
            X(tag); X(zero); X(zero);
            if (c == CH_PEOPLE) xfer_person(f, (sim *)s, &index);
            else xfer_chunk(f, (sim *)s, c, &h, &loot); /* writing leaves the state alone */
            if (f->bad) break;
            const u32 size = (u32)(f->at - f->chunk - CHUNK_HEAD), crc = crc32(f->data + f->chunk + CHUNK_HEAD, size) ^ tag;
            memcpy(f->data + f->chunk + 4, &size, 4);
            memcpy(f->data + f->chunk + 8, &crc, 4);
        }
        if (f->bad) break;
    }
    snprintf(temp, sizeof temp, "%s.tmp", path);
    if (f->bad || write_file(temp, f->data, f->at)) {
        log_msg("save: can't write %s", temp);
        free(f->data);
        unlink(temp);
        return -1;
    }
    free(f->data);
    for (int i = BACKUPS; i > 1; i--) {
        snprintf(from, sizeof from, "%s.%d", path, i - 1);
        snprintf(to, sizeof to, "%s.%d", path, i);
        rename(from, to);
    }
    /* A second name for the old save, so that `path` exists at every moment */
    snprintf(to, sizeof to, "%s.1", path);
    unlink(to);
    if (linkat(AT_FDCWD, path, AT_FDCWD, to, 0) && errno != ENOENT) rename(path, to);
    if (rename(temp, path)) { log_msg("save: can't replace %s", path); unlink(temp); return -1; }
    sync_directory(path);
    return 0;
}

/* --- loading --- */

static u8 *read_file(const char *path, size_t *size) {
    FILE *const f = fopen(path, "rb");
    if (!f) return 0;
    u8 *data = 0;
    if (!fseek(f, 0, SEEK_END)) {
        const long n = ftell(f);
        rewind(f);
        if (n > 0 && n <= MAX_FILE && (data = malloc((size_t)n)) && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = 0; }
        *size = (size_t)n;
    }
    fclose(f);
    return data;
}

static u32 word_at(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }

/* Finds every chunk and checks its sum. 0 when all are there */
static const char *find_chunks(u8 *data, size_t size, io found[CH_COUNT], io *people, int *people_count, u32 *version) {
    if (size < HEADER_SIZE || word_at(data) != SAVE_MAGIC) return "not a save file";
    *version = word_at(data + 4);
    if (*version < 1 || *version > SAVE_VERSION) return "made by another version of the game";
    size_t at = HEADER_SIZE;
    while (at < size) {
        if (size - at < CHUNK_HEAD) return "the file is cut off";
        const u32 tag = word_at(data + at), length = word_at(data + at + 4), crc = word_at(data + at + 8);
        at += CHUNK_HEAD;
        if (length > size - at) return "the file is cut off";
        if ((crc32(data + at, length) ^ tag) != crc) return "the file is damaged";
        for (int c = 0; c < CH_COUNT; c++) if (chunk_tags[c] == tag && chunk_in(c, *version)) {
            if (many(c)) {
                if (*people_count >= (c == CH_PLAYERS ? MAX_PLAYERS : MAX_PEOPLE)) return "the file is damaged";
                people[(*people_count)++] = (io){ .data = data + at, .size = length, .version = *version };
                continue;
            }
            if (found[c].data) return "the file is damaged";
            found[c] = (io){ .data = data + at, .size = length, .version = *version };
        }
        at += length;
    }
    for (int c = 0; c < CH_COUNT; c++) if (!many(c) && chunk_in(c, *version) && !found[c].data) return "the file is cut off";
    return 0;
}

/* The state of a new game, for everything the file doesn't mention */
static void set_empty(sim *n) {
    for (int i = 0; i < MAX_PIECES; i++) { n->pieces[i].def = n->pieces[i].device = n->pieces[i].owner = n->pieces[i].base = NONE16; n->pieces[i].body = PHYS_NONE; }
    for (int i = 0; i < MAX_DROPS; i++) n->drops[i].stack = EMPTY_STACK;
    for (int i = 0; i < MAX_PROJECTILES; i++) n->projectiles[i].thrown = EMPTY_STACK;
    for (int i = 0; i < MAX_CREATURES; i++) { n->creatures[i].body_id = PHYS_NONE; n->creatures[i].target = n->creatures[i].base = NOBODY; }
    for (int i = 0; i < MAX_CONTAINERS; i++) { n->containers[i].body = PHYS_NONE; for (int k = 0; k < CONTAINER_SLOTS; k++) n->containers[i].slot[k] = EMPTY_STACK; }
    for (int i = 0; i < MAX_DEVICES; i++) for (int q = 0; q < QUEUE_LEN; q++) { n->devices[i].queue[q].recipe = NONE16; for (int k = 0; k < 6; k++) n->devices[i].queue[q].inputs[k] = EMPTY_STACK; }
    n->bases[0] = (base_state){ .used = 1, .who = NOBODY };
    for (int i = 0; i < n->layout->node_count; i++) n->nodes[i] = (node_state){ .hp = fresh_hp(n, i), .body = PHYS_NONE };
}

/* World loot comes first in the container table. When content changes its number, all others move along. */
static void move_containers(sim *n, u32 old) {
    const u32 now = (u32)n->layout->loot_count;
    container empty = { .body = PHYS_NONE };
    for (int k = 0; k < CONTAINER_SLOTS; k++) empty.slot[k] = EMPTY_STACK;
    if (old != now) {
        log_msg("save: the world has %u loot places now, it had %u", now, old);
        for (u32 i = now; i < old; i++) n->containers[i] = empty;
        const u32 rest = MAX_CONTAINERS - maxi((int)old, (int)now);
        memmove(&n->containers[now], &n->containers[old], rest * sizeof n->containers[0]);
        for (u32 i = old; i < now; i++) n->containers[i] = empty;
        for (u32 i = now + rest; i < MAX_CONTAINERS; i++) n->containers[i] = empty;
        for (int i = 0; i < MAX_DEVICES; i++) {
            device *const d = &n->devices[i];
            if (d->used && d->container != NONE16) { const u32 at = d->container - old + now; d->container = d->container < old || at >= MAX_CONTAINERS ? NONE16 : (u16)at; }
        }
        for (int i = 0; i < MAX_PLAYERS; i++) n->players[i].open_container = NONE32;
    }
    for (u32 i = 0; i < now; i++) {
        container *const c = &n->containers[i];
        if (!c->used || c->kind != 1) { *c = empty; c->slots = 16; }
        c->used = c->kind = 1;
        c->owner = i;
    }
}

/* Removes references to things that were dropped, so that every remaining one is valid */
static void mend(sim *n) {
    for (int i = 0; i < MAX_DEVICES; i++) {
        device *const d = &n->devices[i];
        if (!d->used) continue;
        const piece *const p = &n->pieces[d->piece];
        const int kind = p->used && p->device == i ? n->c->pieces[p->def].device : DEVICE_NONE;
        if (kind == DEVICE_NONE) { d->used = 0; continue; }
        if (d->kind != kind) { d->filter = filters_items(kind) ? NONE16 : 0; d->kind = (u8)kind; }
        if (d->container == NONE16) continue;
        const container *const c = &n->containers[d->container];
        if (!c->used || c->kind != 0 || c->owner != d->piece) d->container = NONE16;
    }
    for (int i = 0; i < MAX_PIECES; i++) {
        piece *const p = &n->pieces[i];
        if (!p->used) { *p = (piece){ .def = NONE16, .device = NONE16, .owner = NONE16, .base = NONE16, .body = PHYS_NONE }; continue; }
        if (p->device != NONE16 && (!n->devices[p->device].used || n->devices[p->device].piece != (u32)i)) p->device = NONE16;
        if (n->c->pieces[p->def].device == DEVICE_CLIMATE_CORE) p->owner = p->base = NONE16;   /* the world's own */
        if (p->base != NONE16 && !n->bases[p->base].used) p->base = NONE16;
        if (p->base != NONE16) n->bases[p->base].pieces++;
        n->piece_top = i + 1;
    }
    for (int i = 0; i < MAX_DEVICES; i++) if (n->devices[i].used) n->device_top = i + 1;
    for (int i = 0; i < MAX_LINKS; i++) {
        link *const l = &n->links[i];
        if (l->used && (!n->devices[l->a].used || !n->devices[l->b].used)) l->used = 0;
        if (l->used) n->link_top = i + 1;
    }
    n->container_top = n->layout->loot_count;
    for (int i = n->layout->loot_count; i < MAX_CONTAINERS; i++) {
        container *const c = &n->containers[i];
        if (!c->used) continue;
        const u16 at = c->kind == 0 && c->owner != NONE32 ? n->pieces[c->owner].device : NONE16;
        if (c->kind == 1 || (c->kind == 0 && (at == NONE16 || n->devices[at].container != i))) { c->used = 0; continue; }
        n->container_top = i + 1;
    }
    for (int i = 0; i < MAX_CREATURES; i++) {
        creature *const c = &n->creatures[i];
        if (!c->used) continue;
        if (c->target_piece != NONE32 && !n->pieces[c->target_piece].used) c->target_piece = NONE32;
        if (c->target != NOBODY && !n->players[c->target].used) c->target = NOBODY;
        if (c->base != NOBODY && !n->bases[c->base].used) c->base = NOBODY;
    }
    for (int i = 0; i < MAX_DROPS; i++) if (n->drops[i].used && stack_empty(&n->drops[i].stack)) n->drops[i].used = 0;
    n->player_top = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) {
        player *const p = &n->players[i];
        if (!p->used) continue;
        n->player_top = i + 1;
        if (p->bed_piece != NONE32 && !n->pieces[p->bed_piece].used) p->bed_piece = NONE32;
        if (p->open_device != NONE32 && !n->devices[p->open_device].used) p->open_device = NONE32;
        if (p->open_container != NONE32 && !n->containers[p->open_container].used) p->open_container = NONE32;
    }
    for (int i = 0; i < MAX_BASES; i++) {
        base_state *const b = &n->bases[i];
        if (b->used && b->who != NOBODY && !n->players[b->who].used) b->who = NOBODY;
        if (n->rules.online && b->used && !b->pieces && !b->raid) *b = (base_state){ 0 };
    }
    if (!n->rules.online) n->bases[0].used = n->players[0].online = 1;
}

/* The same for everything about people: every reference left is to somebody who is there, every crew is made of its
 * members, every bed has the one sleeper who names it. A file is never refused for any of this. */
static void mend_people(sim *n, u32 version) {
    const sim *const s = n;
    char name[NAME_SIZE];
    n->people_top = 0;
    for (u32 i = 0; i < MAX_PEOPLE; i++) {
        person *const q = &n->people[i];
        if (!q->used) continue;
        n->people_top = (int)i + 1;
        sim_name_clean(name, q->name, NAME_SIZE); memcpy(q->name, name, NAME_SIZE);
        player *const p = q->slot < MAX_PLAYERS ? &n->players[q->slot] : &q->saved;
        p->used = 1; p->person = (u16)i;
        if (p->look) p->look = look_make(look_of(p->look));       /* there may have been more to choose from */
        if (n->rules.online && version < 4) person_look(p);
        if (p->seat && !n->pieces[p->seat - 1].used) p->seat = 0;
        if (q->slot >= MAX_PLAYERS) { q->slot = NOBODY; p->online = 0; }
        if (!p->online) { p->leaving = 0; p->open_device = p->open_container = NONE32; }
        if (p->bed_piece != NONE32 && !n->pieces[p->bed_piece].used) p->bed_piece = NONE32;
        if (q->invite && !n->crews[q->invite - 1].used) q->invite = 0;
        if (q->grace_person && !n->people[q->grace_person - 1].used) q->grace_person = 0;
    }
    for (u32 i = 0; i < MAX_CREWS; i++) {
        crew *const c = &n->crews[i];
        if (!c->used) continue;
        int kept = 0, founder = 0;
        for (int k = 0; k < c->count; k++) {
            const u16 m = c->member[k];
            int twice = 0;
            for (int j = 0; j < kept; j++) twice |= c->member[j] == m;
            if (twice || !n->people[m].used || n->people[m].crew != i + 1) continue;
            founder |= m == c->founder;
            c->member[kept++] = m;
        }
        if (!kept) { memset(c, 0, sizeof *c); continue; }
        for (int k = kept; k < CREW_SIZE; k++) c->member[k] = 0;
        c->count = (u8)kept;
        if (!founder) c->founder = c->member[0];
        if (sim_name_clean(name, c->name, NAME_SIZE) < 3) snprintf(name, sizeof name, "Crew %u", i + 1);
        memcpy(c->name, name, NAME_SIZE);
    }
    for (int i = 0; i < n->people_top; i++) {                 /* in a crew means: on its list */
        person *const q = &n->people[i];
        const crew *const c = q->used && q->crew ? &n->crews[q->crew - 1] : 0;
        int listed = 0;
        for (int k = 0; c && c->used && k < c->count; k++) listed |= c->member[k] == i;
        if (q->used && !listed) q->crew = 0;
    }
    for (int i = 0; i < MAX_BASES; i++) if (n->bases[i].holder && !n->people[n->bases[i].holder - 1].used) n->bases[i].holder = 0;
    for (int i = 0; i < n->piece_top; i++) {
        piece *const p = &n->pieces[i];
        if (!p->used) continue;
        if (p->owner != NOBODY && !(p->owner < MAX_PEOPLE && n->people[p->owner].used)) p->owner = NOBODY;
        if (version < 3 && n->c->pieces[p->def].device == DEVICE_BED) p->lock = LOCK_PRIVATE;
        /* Before version 3 nobody held a base: whoever's piece comes first does */
        if (version < 3 && p->owner != NOBODY && p->base != NONE16 && !n->bases[p->base].holder) n->bases[p->base].holder = (u16)(p->owner + 1);
    }
    /* Before version 3 everybody built where they liked. Who built in one base are a crew now: without one, what all
     * but the first built there would pass to the first */
    for (int i = 0; version < 3 && i < n->piece_top; i++) {
        const piece *const p = &n->pieces[i];
        if (!p->used || p->owner == NOBODY || p->base == NONE16 || !n->bases[p->base].holder) continue;
        const u16 hi = (u16)(n->bases[p->base].holder - 1);
        person *const h = &n->people[hi], *const o = &n->people[p->owner];
        if (h == o || (h->crew && o->crew)) continue;
        if (!h->crew) {
            u32 k = 0;
            while (k < MAX_CREWS && n->crews[k].used) k++;
            if (k == MAX_CREWS) continue;
            n->crews[k] = (crew){ .used = 1, .count = 1, .founder = hi, .member = { hi }, .changed = (u32)n->tick, .since = n->tick };
            snprintf(n->crews[k].name, NAME_SIZE, "Crew %u", k + 1);
            h->crew = (u16)(k + 1);
        }
        crew *const c = &n->crews[h->crew - 1];
        if (c->count >= CREW_SIZE) continue;
        c->member[c->count++] = p->owner;
        o->crew = h->crew;
    }
    for (int i = 0; i < n->device_top; i++) {
        device *const d = &n->devices[i];
        if (!d->used) continue;
        if (d->kind == DEVICE_BED || (d->user && !n->people[d->user - 1].used)) d->user = 0;
        if (d->target != NONE32 && d->target >= TURRET_AT_PLAYER && !n->players[d->target - TURRET_AT_PLAYER].used) d->target = NONE32;
        for (int k = 0; k < QUEUE_LEN && d->queue[k].count; k++) if (d->queue[k].who >= MAX_PEOPLE || !n->people[d->queue[k].who].used) d->queue[k].who = NOBODY;
    }
    for (u32 i = 0; i < (u32)n->people_top; i++) {             /* a bed is its sleeper's by their word, the first one's if two say so */
        player *const p = person_state(n, i);
        if (!p || p->bed_piece == NONE32) continue;
        const u16 dev = n->pieces[p->bed_piece].device;
        if (dev == NONE16 || n->devices[dev].kind != DEVICE_BED || n->devices[dev].user) { p->bed_piece = NONE32; continue; }
        n->devices[dev].user = (u16)(i + 1);
    }
    for (int i = n->layout->loot_count; i < n->container_top; i++) {
        container *const c = &n->containers[i];
        if (c->used && c->kind == 2 && c->player != NOBODY && !(c->player < MAX_PEOPLE && n->people[c->player].used)) c->player = NOBODY;
    }
    for (int i = 0; i < MAX_DROPS; i++) if (n->drops[i].from && !n->people[n->drops[i].from - 1].used) n->drops[i].from = 0;
    for (int i = 0; i < MAX_PROJECTILES; i++) {
        projectile *const p = &n->projectiles[i];
        if (p->used && p->from_player && !(p->owner < MAX_PEOPLE && n->people[p->owner].used)) { p->used = 0; p->thrown = EMPTY_STACK; }
    }
    for (int i = 0; i < 5; i++) {
        if (n->climate_by[i].person && (i >= s->climate_stage || !n->people[n->climate_by[i].person - 1].used)) n->climate_by[i].person = 0;
        sim_name_clean(name, n->climate_by[i].name, NAME_SIZE); memcpy(n->climate_by[i].name, name, NAME_SIZE);
        if (i >= s->climate_stage) n->climate_by[i] = (typeof(n->climate_by[i])){ 0 };
    }
    n->rights_dirty = n->rules.online;           /* not saved: the first tick writes down again who owns what */
}

static const char *read_state(sim *n, world_map map, u8 *data, size_t size, id_maps *maps) {
    io found[CH_COUNT] = { 0 }, *const people = calloc(MAX_PEOPLE, sizeof *people);
    head h = { 0 };
    u32 loot = 0, version = 0;
    int people_count = 0;
    const char *why = !people ? "out of memory" : find_chunks(data, size, found, people, &people_count, &version);
    if (!why) set_empty(n);
    if (!why && version == 1) { player_blank(&n->players[0]); n->players[0].online = 1; }
    for (enum chunk c = 0; c < CH_COUNT && !why; c++) {
        if (!chunk_in(c, version)) continue;
        for (int k = 0; k < (many(c) ? people_count : 1) && !why; k++) {
            io *const f = many(c) ? &people[k] : &found[c];
            u32 slot = 0;
            f->maps = maps;
            if (many(c)) {
                const u32 at = f->size >= 4 ? word_at(f->data) : NONE32;     /* the same one twice: not a file this game wrote */
                if (c == CH_PLAYERS ? at < MAX_PLAYERS && n->players[at].used : at < MAX_PEOPLE && n->people[at].used) why = "the file is damaged";
                else if (c == CH_PLAYERS) xfer_player2(f, n, &slot);
                else xfer_person(f, n, &slot);
            } else xfer_chunk(f, n, c, &h, &loot);
            if (!why && (f->bad || f->at != f->size)) why = "the file is damaged";
            if (!why && c == CH_HEAD && (h.seed != n->seed || h.map != (u32)map || h.gen != n->gen)) why = "the save belongs to another world";
        }
    }
    free(people);
    if (why) return why;
    if (!n->rules.online && (!n->players[0].used || people_count > 1)) return "the file is damaged";   /* alone means: exactly player 0 */
    if (version >= 5 && n->weather.map != h.map) return "the file is damaged";
    n->weather.map = (u8)map;
    n->tick = h.tick;
    n->time = h.time;
    /* Before version 3 the slot was the person */
    for (u32 i = 0; i < MAX_PLAYERS && version < 3; i++) {
        if (!n->players[i].used) continue;
        n->people[i] = (person){ .used = 1, .slot = (u16)i, .rights = (u32)n->tick - 3600u, .seen = n->tick };
        n->players[i].person = (u16)i;
    }
    if (!n->rules.online && !(n->people[0].used && n->people[0].slot == 0)) return "the file is damaged";
    move_containers(n, loot);
    mend(n);
    mend_people(n, version);
    if (version == 1) {                          /* what the file could not know: everything built is the one base */
        for (int i = 0; i < n->piece_top; i++) if (n->pieces[i].used && n->pieces[i].owner != NONE16) { n->pieces[i].base = 0; n->bases[0].pieces++; }
    }
    return 0;
}

int sim_load(sim *s, const char *path, char *error, size_t error_size) {
    size_t size = 0;
    u8 *const data = read_file(path, &size);
    /* Everything is read into a second state. The running one changes only when nothing can fail any more. */
    sim *const n = calloc(1, sizeof *n);
    id_maps *const maps = calloc(1, sizeof *maps);
    const char *why = !data ? "can't read the file" : !n || !maps ? "out of memory" : 0;
    if (!why) {
        n->c = s->c;
        n->layout = s->layout;
        n->seed = s->seed;
        n->gen = s->gen;
        why = read_state(n, (world_map)(s->ground ? s->ground->map : s->weather.map), data, size, maps);
    }
    if (!why) {
        /* The records of people are most of the state and nearly all of them empty: only as far as either reaches */
        const size_t first = offsetof(sim, seed), end = offsetof(sim, people) + sizeof(person) * (size_t)maxi(s->people_top, n->people_top);
        static_assert(offsetof(sim, people) + sizeof s->people == sizeof *s, "people are the last of the state");
        memcpy((u8 *)s + first, (const u8 *)n + first, end - first);
        s->derived_key = 0; /* other modules' caches belong to the old state */
        sim_rebuild(s);
        /* Worlds of before kept the place of a bed that was gone: who has none starts at the camp */
        for (u32 i = 0; i < (u32)s->people_top && s->layout->poi_count; i++) {
            player *const p = s->people[i].used ? person_state(s, i) : 0;
            const vec3 camp = s->layout->pois[0].pos;
            if (p && p->bed_piece == NONE32 && hypotf(p->spawn.x - camp.x, p->spawn.z - camp.z) > CAMP_SAFE) p->spawn = player_shore(s, NOBODY);
        }
    }
    if (error && error_size) snprintf(error, error_size, "%s", why ? why : "");
    free(maps);
    free(n);
    free(data);
    return why ? -1 : 0;
}

int save_peek(const char *path, u64 *seed, world_map *map, int *gen, double *time) {
    u8 data[HEADER_SIZE + CHUNK_HEAD + HEAD_BYTES];
    FILE *const file = fopen(path, "rb");
    if (!file) return -1;
    const size_t got = fread(data, 1, sizeof data, file);
    fclose(file);
    if (got < HEADER_SIZE + CHUNK_HEAD + HEAD_OLD || word_at(data) != SAVE_MAGIC || word_at(data + 4) < 1 || word_at(data + 4) > SAVE_VERSION || word_at(data + 8) != chunk_tags[CH_HEAD]) return -1;
    const u32 version = word_at(data + 4), bytes = head_bytes(version);
    if (got < HEADER_SIZE + CHUNK_HEAD + bytes || word_at(data + 12) != bytes || (crc32(data + HEADER_SIZE + CHUNK_HEAD, bytes) ^ chunk_tags[CH_HEAD]) != word_at(data + 16)) return -1;
    head h = { 0 };
    io f = { .data = data + HEADER_SIZE + CHUNK_HEAD, .size = bytes, .version = version };
    xfer_head(&f, &h);
    if (f.bad) return -1;
    if (seed) *seed = h.seed;
    if (map) *map = (world_map)h.map;
    if (gen) *gen = (int)h.gen;
    if (time) *time = h.time;
    return 0;
}
