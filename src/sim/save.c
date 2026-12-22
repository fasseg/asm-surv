/* Save files: a header, then chunks of { tag, size, crc, payload }, little endian.
 * Indices into content are saved as they are, next to a table of the ids they stood for, and translated by id when loading.
 * One xfer_* function per struct both writes and reads, so the two can't drift apart. */
#include "sim/sim.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#define link unistd_link /* sim.h has a type of that name, linkat() does the same */
#include <unistd.h>
#undef link

enum { SAVE_MAGIC = 0x56525341 /* "ASRV" */, SAVE_VERSION = 1, HEADER_SIZE = 8, CHUNK_HEAD = 12, MAX_FILE = 64 << 20, BACKUPS = 3 };
#define TAG(a, b, c, d) ((u32)(a) | (u32)(b) << 8 | (u32)(c) << 16 | (u32)(d) << 24)
enum chunk { CH_HEAD, CH_IDS, CH_WORLD, CH_PLAYER, CH_KNOWN, CH_PIECES, CH_DEVICES, CH_LINKS, CH_CONTAINERS, CH_NODES, CH_CREATURES, CH_DROPS, CH_PROJECTILES, CH_ROOMS, CH_END, CH_COUNT };
static const u32 chunk_tags[CH_COUNT] = { TAG('H','E','A','D'), TAG('I','D','S',' '), TAG('W','R','L','D'), TAG('P','L','Y','R'), TAG('K','N','O','W'), TAG('P','I','E','C'),
    TAG('D','E','V','I'), TAG('L','I','N','K'), TAG('C','O','N','T'), TAG('N','O','D','E'), TAG('C','R','E','A'), TAG('D','R','O','P'), TAG('P','R','O','J'), TAG('R','O','O','M'), TAG('E','N','D',' ') };

typedef enum table { T_ITEM, T_MATERIAL, T_RECIPE, T_RESEARCH, T_PIECE, T_CREATURE, T_NODE, T_COUNT } table;
static const char *const table_names[T_COUNT] = { "item", "material", "recipe", "research", "piece", "creature", "node" };
enum { MAX_IDS = 512 };
typedef struct id_map { int count; u16 to[MAX_IDS]; u8 told[MAX_IDS]; char name[MAX_IDS][40]; } id_map;
typedef struct id_maps { id_map t[T_COUNT]; } id_maps;

typedef struct io {
    u8 *data; size_t at, size;     /* size: capacity when writing */
    int writing, bad;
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

static void xfer_world(io *f, sim *s) {
    weather *const w = &s->weather;
    X(s->rng.state);
    X(w->kind); X(w->next); X(w->season); X(w->pad);
    below(f, w->kind, WEATHER_KIND_COUNT); below(f, w->next, WEATHER_KIND_COUNT); below(f, w->season, SEASON_COUNT);
    F(w->intensity); F(w->remaining); F(w->wind); F(w->wind_yaw); F(w->cloud); F(w->rain); F(w->snow); F(w->dust); F(w->acid); F(w->flood);
    index_or_none(f, &s->open_container, MAX_CONTAINERS); index_or_none(f, &s->open_device, MAX_DEVICES);
    X(s->insight); X(s->climate_stage); below(f, s->climate_stage, 6);
    F(s->raid_heat); F(s->raid_timer); X(s->raid_active);
    sim_cheats *const c = &s->cheats;
    X(c->god); X(c->noclip); X(c->build_free); X(c->craft_free); X(c->no_ai); X(c->no_weather); X(c->pad);
    sim_stats *const t = &s->stats;
    X(t->kills); X(t->crafted); X(t->built); X(t->harvested); X(t->deaths); X(t->raids_survived); F(t->distance);
}

static void xfer_piece(io *f, piece *p) {
    content_id(f, T_PIECE, &p->def); X(p->open); X(p->on); X(p->room_sides);
    X(p->device); if (p->device != NONE16) below(f, p->device, MAX_DEVICES);
    position(f, &p->pos); F(p->yaw); F(p->hp); F(p->stability);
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
    XFER_QUEUE(d->queue, );
    F(d->progress); F(d->timer); F(d->aim_yaw); F(d->aim_pitch); index_or_none(f, &d->target, MAX_CREATURES);
    d->used = 1;
}

static void xfer_container(io *f, container *c) {
    X(c->slots); below(f, c->slots, CONTAINER_SLOTS + 1); X(c->looted); X(c->kind); below(f, c->kind, 3);
    X(c->owner); if (c->kind != 1) { if (c->owner != NONE32) below(f, c->owner, c->kind ? MAX_CREATURES : MAX_PIECES); }
    if (c->kind == 2) position(f, &c->pos);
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
    c->used = c->def != NONE16;
}

static void xfer_drop(io *f, drop *d) {
    xfer_stack(f, &d->stack); position(f, &d->pos); vector(f, &d->vel); F(d->age);
    d->used = 1;
}

static void xfer_projectile(io *f, projectile *p) {
    X(p->from_player); X(p->damage_type); below(f, p->damage_type, DMG_COUNT); X(p->kind); below(f, p->kind, PROJ_FIRE + 1);
    position(f, &p->pos); vector(f, &p->vel); F(p->damage); F(p->penetration); F(p->blast); F(p->life); F(p->gravity);
    content_id(f, T_ITEM, &p->item); X(p->pad); xfer_stack(f, &p->thrown);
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
        X(i); below(f, (u32)i, MAX_NODES); content_id(f, T_NODE, &type); F(x); F(z); F(state.hp); F(state.respawn); X(state.gone);
        if (f->bad) return;
        /* New node kinds shift the list, the place still tells which one it was */
        if (i >= w->node_count || !same_place(&w->nodes[i], type, x, z)) for (i = 0; i < w->node_count && !same_place(&w->nodes[i], type, x, z); i++) {}
        if (i < w->node_count) s->nodes[i] = state; else lost++;
    }
    if (lost) log_msg("save: %d changed trees and rocks are not in this world any more", lost);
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

typedef struct head { u64 seed, tick, content; double time; } head;

static void xfer_head(io *f, head *h) {
    X(h->seed); X(h->tick); X(h->content); X(h->time);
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
    case CH_PLAYER: xfer_player(f, &s->player); break;
    case CH_KNOWN: xfer_marks(f, T_RESEARCH, s->known, MAX_RESEARCH); xfer_marks(f, T_ITEM, s->studied, MAX_ITEMS); break;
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
    io file = { .writing = 1 }, *const f = &file;
    u32 magic = SAVE_MAGIC, version = SAVE_VERSION, loot = (u32)s->layout->loot_count;
    head h = { s->seed, s->tick, content_hash(s->c), s->time };
    X(magic); X(version);
    for (enum chunk c = 0; c < CH_COUNT; c++) {
        u32 tag = chunk_tags[c], zero = 0;
        f->chunk = f->at;
        X(tag); X(zero); X(zero);
        xfer_chunk(f, (sim *)s, c, &h, &loot); /* writing leaves the state alone */
        if (f->bad) break;
        const u32 size = (u32)(f->at - f->chunk - CHUNK_HEAD), crc = crc32(f->data + f->chunk + CHUNK_HEAD, size) ^ tag;
        memcpy(f->data + f->chunk + 4, &size, 4);
        memcpy(f->data + f->chunk + 8, &crc, 4);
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
static const char *find_chunks(u8 *data, size_t size, io found[CH_COUNT]) {
    if (size < HEADER_SIZE || word_at(data) != SAVE_MAGIC) return "not a save file";
    if (word_at(data + 4) != SAVE_VERSION) return "made by another version of the game";
    size_t at = HEADER_SIZE;
    while (at < size) {
        if (size - at < CHUNK_HEAD) return "the file is cut off";
        const u32 tag = word_at(data + at), length = word_at(data + at + 4), crc = word_at(data + at + 8);
        at += CHUNK_HEAD;
        if (length > size - at) return "the file is cut off";
        if ((crc32(data + at, length) ^ tag) != crc) return "the file is damaged";
        for (int c = 0; c < CH_COUNT; c++) if (chunk_tags[c] == tag) {
            if (found[c].data) return "the file is damaged";
            found[c] = (io){ .data = data + at, .size = length };
        }
        at += length;
    }
    for (int c = 0; c < CH_COUNT; c++) if (!found[c].data) return "the file is cut off";
    return 0;
}

/* The state of a new game, for everything the file doesn't mention */
static void set_empty(sim *n) {
    for (int i = 0; i < MAX_PIECES; i++) { n->pieces[i].def = n->pieces[i].device = NONE16; n->pieces[i].body = PHYS_NONE; }
    for (int i = 0; i < MAX_DROPS; i++) n->drops[i].stack = EMPTY_STACK;
    for (int i = 0; i < MAX_PROJECTILES; i++) n->projectiles[i].thrown = EMPTY_STACK;
    for (int i = 0; i < MAX_CREATURES; i++) n->creatures[i].body_id = PHYS_NONE;
    for (int i = 0; i < MAX_CONTAINERS; i++) { n->containers[i].body = PHYS_NONE; for (int k = 0; k < CONTAINER_SLOTS; k++) n->containers[i].slot[k] = EMPTY_STACK; }
    for (int i = 0; i < MAX_DEVICES; i++) for (int q = 0; q < QUEUE_LEN; q++) { n->devices[i].queue[q].recipe = NONE16; for (int k = 0; k < 6; k++) n->devices[i].queue[q].inputs[k] = EMPTY_STACK; }
    for (int i = 0; i < BAG_SLOTS; i++) n->player.bag[i] = EMPTY_STACK;
    for (int i = 0; i < WEAR_COUNT; i++) n->player.worn[i] = EMPTY_STACK;
    for (int q = 0; q < QUEUE_LEN; q++) for (int k = 0; k < 6; k++) n->player.craft[q].inputs[k] = EMPTY_STACK;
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
        n->open_container = NONE32;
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
        if (!p->used) { *p = (piece){ .def = NONE16, .device = NONE16, .body = PHYS_NONE }; continue; }
        if (p->device != NONE16 && (!n->devices[p->device].used || n->devices[p->device].piece != (u32)i)) p->device = NONE16;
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
    for (int i = 0; i < MAX_CREATURES; i++) if (n->creatures[i].used && n->creatures[i].target_piece != NONE32 && !n->pieces[n->creatures[i].target_piece].used) n->creatures[i].target_piece = NONE32;
    for (int i = 0; i < MAX_DROPS; i++) if (n->drops[i].used && stack_empty(&n->drops[i].stack)) n->drops[i].used = 0;
    if (n->player.bed_piece != NONE32 && !n->pieces[n->player.bed_piece].used) n->player.bed_piece = NONE32;
    if (n->open_device != NONE32 && !n->devices[n->open_device].used) n->open_device = NONE32;
    if (n->open_container != NONE32 && !n->containers[n->open_container].used) n->open_container = NONE32;
}

static const char *read_state(sim *n, u8 *data, size_t size, id_maps *maps) {
    io found[CH_COUNT] = { 0 };
    head h = { 0 };
    u32 loot = 0;
    const char *const why = find_chunks(data, size, found);
    if (why) return why;
    set_empty(n);
    for (enum chunk c = 0; c < CH_COUNT; c++) {
        io *const f = &found[c];
        f->maps = maps;
        xfer_chunk(f, n, c, &h, &loot);
        if (f->bad || f->at != f->size) return "the file is damaged";
        if (c == CH_HEAD && h.seed != n->seed) return "the save belongs to another world";
    }
    n->tick = h.tick;
    n->time = h.time;
    move_containers(n, loot);
    mend(n);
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
        why = read_state(n, data, size, maps);
    }
    if (!why) {
        const size_t first = offsetof(sim, seed);
        memcpy((u8 *)s + first, (const u8 *)n + first, sizeof *s - first);
        s->derived_key = 0; /* other modules' caches belong to the old state */
        sim_rebuild(s);
    }
    if (error && error_size) snprintf(error, error_size, "%s", why ? why : "");
    free(maps);
    free(n);
    free(data);
    return why ? -1 : 0;
}

int save_peek(const char *path, u64 *seed, double *time) {
    u8 data[HEADER_SIZE + CHUNK_HEAD + sizeof(head)];
    FILE *const file = fopen(path, "rb");
    if (!file) return -1;
    const size_t got = fread(data, 1, sizeof data, file);
    fclose(file);
    if (got != sizeof data || word_at(data) != SAVE_MAGIC || word_at(data + 4) != SAVE_VERSION || word_at(data + 8) != chunk_tags[CH_HEAD]) return -1;
    if (word_at(data + 12) != sizeof(head) || (crc32(data + HEADER_SIZE + CHUNK_HEAD, sizeof(head)) ^ chunk_tags[CH_HEAD]) != word_at(data + 16)) return -1;
    head h = { 0 };
    io f = { .data = data + HEADER_SIZE + CHUNK_HEAD, .size = sizeof(head) };
    xfer_head(&f, &h);
    if (f.bad) return -1;
    if (seed) *seed = h.seed;
    if (time) *time = h.time;
    return 0;
}
