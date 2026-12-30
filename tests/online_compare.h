/* Is a client's copy of the world what the server's world says it should be? For tests/test_online_*.c.
 * Looks at what that client has to know: the things in the squares within reach, from outside; all of its own; what
 * is in the container and the device it has open. Returns the number of differences and prints the first `say`. */
#pragma once
#include "net/server.h"
#include "net/client.h"

[[maybe_unused]] static int cmp_square_near(vec3 thing, vec3 eye, float reach) {
    const float size = 2 * WORLD_HALF / THING_GRID;
    const u32 c = thing_cell(thing);
    const float x0 = (float)(c % THING_GRID) * size - WORLD_HALF, z0 = (float)(c / THING_GRID) * size - WORLD_HALF;
    const float dx = maxf(maxf(x0 - eye.x, eye.x - (x0 + size)), 0), dz = maxf(maxf(z0 - eye.z, eye.z - (z0 + size)), 0);
    return dx * dx + dz * dz <= reach * reach;
}
static int cmp_stack(const item_stack *a, const item_stack *b) {
    if (stack_empty(a) || stack_empty(b)) return stack_empty(a) != stack_empty(b);
    return a->item != b->item || a->count != b->count || a->durability != b->durability || a->charge != b->charge || a->quality != b->quality
        || a->material != b->material || a->flags != b->flags || memcmp(a->parts, b->parts, sizeof a->parts) != 0;
}
#define CMP_DIFF(...) do { if (bad++ < say) { printf("    differs: " __VA_ARGS__); printf("\n"); } } while (0)

[[maybe_unused]] static int online_differs(const sim *t, const sim *c, u32 me, int say) {
    int bad = 0;
    const player *const tp = &t->players[me], *const cp = &c->players[me];
    const vec3 eye = tp->body.pos;
    static const char *const names[TK_COUNT] = { "piece", "device", "link", "container", "drop", "node" };
    for (int kind = 0; kind < TK_COUNT; kind++) {
        const int tops[TK_COUNT][2] = { { t->piece_top, c->piece_top }, { t->device_top, c->device_top }, { t->link_top, c->link_top }, { t->container_top, c->container_top },
                                        { t->drop_top, c->drop_top }, { t->layout->node_count, c->layout->node_count } };
        for (int i = 0; i < maxi(tops[kind][0], tops[kind][1]); i++) {
            vec3 pt, pc;
            const int there = proto_thing_at(t, kind, (u32)i, &pt), known = proto_thing_at(c, kind, (u32)i, &pc);
            if (!there && !known) continue;
            /* what counts is where it is; where a copy stands that has no original any more only says which square was forgotten */
            if (!cmp_square_near(there ? pt : pc, eye, things_reach(kind))) continue;
            if (there != known) { CMP_DIFF("%s %d is %s here and %s there", names[kind], i, there ? "there" : "gone", known ? "there" : "gone"); continue; }
            switch (kind) {
            case TK_PIECE: {
                const piece *a = &t->pieces[i], *b = &c->pieces[i];
                if (a->def != b->def || memcmp(&a->pos, &b->pos, sizeof a->pos) || a->yaw != b->yaw || a->hp != b->hp || fabsf(a->stability - b->stability) > 1.0f / 255 + 1e-5f || a->open != b->open || a->on != b->on
                    || a->device != b->device || a->owner != b->owner || a->lock != b->lock || a->base != b->base || a->room_sides != b->room_sides)
                    CMP_DIFF("piece %d (%s): hp %g/%g, stability %g/%g, open %d/%d, on %d/%d, device %d/%d, owner %d/%d, sides %d/%d", i, t->c->pieces[a->def].id, (double)a->hp, (double)b->hp,
                             (double)a->stability, (double)b->stability, a->open, b->open, a->on, b->on, a->device, b->device, a->owner, b->owner, a->room_sides, b->room_sides);
                /* whose it is in effect follows from who is who: the copy must come to the server's answer by the same rules */
                for (int r = 0; r <= RIGHT_LOCK; r++) if (sim_may(t, me, (u32)i, (right_kind)r) != sim_may(c, me, (u32)i, (right_kind)r))
                    CMP_DIFF("piece %d (%s) of person %d, lock %d/%d, base %d/%d: right %d is %d there and %d here", i, t->c->pieces[a->def].id, a->owner, a->lock, b->lock, a->base, b->base, r, sim_may(t, me, (u32)i, (right_kind)r), sim_may(c, me, (u32)i, (right_kind)r));
                if (a->owner < MAX_PEOPLE && t->people[a->owner].used && (!c->people[a->owner].used || strcmp(c->people[a->owner].name, t->people[a->owner].name) || c->people[a->owner].crew != t->people[a->owner].crew))
                    CMP_DIFF("piece %d is of person %d, \"%s\" of crew %d, here \"%s\" of crew %d", i, a->owner, t->people[a->owner].name, t->people[a->owner].crew, c->people[a->owner].name, c->people[a->owner].crew);
                if ((a->body != PHYS_NONE) != (b->body != PHYS_NONE)) CMP_DIFF("piece %d (%s) has %s body here", i, t->c->pieces[a->def].id, a->body != PHYS_NONE ? "a" : "no");
                break;
            }
            case TK_DEVICE: {
                const device *a = &t->devices[i], *b = &c->devices[i];
                const int lit_a = (int)(clampf(a->satisfied, 0, 1) * 8), lit_b = (int)(clampf(b->satisfied, 0, 1) * 8);
                if (a->kind != b->kind || a->active != b->active || a->starved != b->starved || a->piece != b->piece || a->container != b->container || a->filter != b->filter || a->target != b->target
                    || lit_a != lit_b || (a->fuel > 0) != (b->fuel > 0) || (a->queue[0].count != 0) != (b->queue[0].count != 0)
                    || fabsf(remainderf(a->aim_yaw - b->aim_yaw, 2 * PI_F)) > 0.03f || fabsf(a->aim_pitch - b->aim_pitch) > 0.03f)
                    CMP_DIFF("device %d: kind %d/%d, active %d/%d, starved %d/%d, piece %u/%u, container %d/%d, lit %d/%d, burns %d/%d, works %d/%d, aim %g/%g", i, a->kind, b->kind, a->active, b->active,
                             a->starved, b->starved, a->piece, b->piece, a->container, b->container, lit_a, lit_b, a->fuel > 0, b->fuel > 0, a->queue[0].count != 0, b->queue[0].count != 0, (double)a->aim_yaw, (double)b->aim_yaw);
                /* may it be opened? Whose work is in it, and for how long it stays theirs, came with the device */
                if (sim_may_open(t, me, (u32)i) != sim_may_open(c, me, (u32)i)) CMP_DIFF("device %d: to open it is %d there and %d here (user %d/%d, queue of %d/%d)", i, sim_may_open(t, me, (u32)i), sim_may_open(c, me, (u32)i), a->user, b->user, a->queue[0].who, b->queue[0].who);
                break;
            }
            case TK_LINK: if (memcmp(&t->links[i], &c->links[i], sizeof(link))) CMP_DIFF("link %d", i); break;
            case TK_BOX: {
                const container *a = &t->containers[i], *b = &c->containers[i];
                if (a->slots != b->slots || a->looted != b->looted || a->kind != b->kind || a->owner != b->owner || (a->kind == 2 && (a->player != b->player || v3_dist(a->pos, b->pos) > 1e-4f)))
                    CMP_DIFF("container %d: slots %d/%d, looted %d/%d, kind %d/%d, owner %u/%u", i, a->slots, b->slots, a->looted, b->looted, a->kind, b->kind, a->owner, b->owner);
                if (a->kind == 2 && (a->body != PHYS_NONE) != (b->body != PHYS_NONE)) CMP_DIFF("what was left behind, %d, has %s body here", i, a->body != PHYS_NONE ? "a" : "no");
                break;
            }
            case TK_DROP: if (cmp_stack(&t->drops[i].stack, &c->drops[i].stack) || v3_dist(t->drops[i].pos, c->drops[i].pos) > 1e-4f) CMP_DIFF("drop %d", i); break;
            default:
                if (t->nodes[i].gone != c->nodes[i].gone || t->nodes[i].hp != c->nodes[i].hp) CMP_DIFF("node %d: gone %d/%d, hp %g/%g", i, t->nodes[i].gone, c->nodes[i].gone, (double)t->nodes[i].hp, (double)c->nodes[i].hp);
                if ((t->nodes[i].body != PHYS_NONE) != (c->nodes[i].body != PHYS_NONE)) CMP_DIFF("node %d has %s body here", i, t->nodes[i].body != PHYS_NONE ? "a" : "no");
                break;
            }
        }
    }
    /* its own */
    for (int i = 0; i < BAG_SLOTS; i++) if (cmp_stack(&tp->bag[i], &cp->bag[i])) CMP_DIFF("bag slot %d: item %d x%d here, %d x%d there", i, tp->bag[i].item, tp->bag[i].count, cp->bag[i].item, cp->bag[i].count);
    for (int i = 0; i < WEAR_COUNT; i++) if (cmp_stack(&tp->worn[i], &cp->worn[i])) CMP_DIFF("worn %d", i);
    for (int i = 0; i < QUEUE_LEN; i++) {
        if (!tp->craft[i].count && !cp->craft[i].count) continue;
        int in = 0;
        for (int k = 0; k < 6; k++) in += cmp_stack(&tp->craft[i].inputs[k], &cp->craft[i].inputs[k]);
        if (tp->craft[i].count != cp->craft[i].count || tp->craft[i].recipe != cp->craft[i].recipe || in) CMP_DIFF("craft queue %d: %d x%d here, %d x%d there", i, tp->craft[i].recipe, tp->craft[i].count, cp->craft[i].recipe, cp->craft[i].count);
    }
    if (memcmp(tp->known, cp->known, sizeof tp->known)) CMP_DIFF("what is researched");
    if (memcmp(tp->studied, cp->studied, sizeof tp->studied)) CMP_DIFF("what was studied");
    if (tp->insight != cp->insight) CMP_DIFF("insight %u/%u", tp->insight, cp->insight);
    for (int i = 0; i < SKILL_COUNT; i++) if (fabsf(tp->skill[i] - cp->skill[i]) > 0.01f) CMP_DIFF("skill %d: %g/%g", i, (double)tp->skill[i], (double)cp->skill[i]);
    if (tp->bed_piece != cp->bed_piece || tp->open_container != cp->open_container || tp->open_device != cp->open_device) CMP_DIFF("bed %u/%u, open container %u/%u, open device %u/%u", tp->bed_piece, cp->bed_piece, tp->open_container, cp->open_container, tp->open_device, cp->open_device);
    if (tp->stats.kills != cp->stats.kills || tp->stats.crafted != cp->stats.crafted || tp->stats.built != cp->stats.built || tp->stats.harvested != cp->stats.harvested || tp->stats.deaths != cp->stats.deaths) CMP_DIFF("the counts");
    if (tp->hotbar != cp->hotbar || tp->life.dead != cp->life.dead || tp->life.sleeping != cp->life.sleeping) CMP_DIFF("hotbar %d/%d, dead %d/%d, asleep %d/%d", tp->hotbar, cp->hotbar, tp->life.dead, cp->life.dead, tp->life.sleeping, cp->life.sleeping);
    if (fabsf(tp->life.health - cp->life.health) > 0.6f || fabsf(tp->life.food - cp->life.food) > 0.6f || fabsf(tp->life.water - cp->life.water) > 0.6f) CMP_DIFF("health %g/%g, food %g/%g, water %g/%g", (double)tp->life.health, (double)cp->life.health, (double)tp->life.food, (double)cp->life.food, (double)tp->life.water, (double)cp->life.water);
    if (t->climate_stage != c->climate_stage || t->weather.kind != c->weather.kind || fabs(t->time - c->time) > 1.0) CMP_DIFF("stage %d/%d, weather %d/%d, time %.2f/%.2f", t->climate_stage, c->climate_stage, t->weather.kind, c->weather.kind, t->time, c->time);
    /* the chests it draws on: the same as the server would let it, and what is in them */
    static stock_list there, here;
    stock_open(t, me, &there); stock_open(c, me, &here);
    if (there.chests != here.chests) CMP_DIFF("it draws on %d chests, and thinks %d", there.chests, here.chests);
    for (int i = 0; i < there.chests && i < here.chests; i++) {
        int k = 0;
        while (k < here.chests && here.box[k] != there.box[i]) k++;
        if (k == here.chests) { CMP_DIFF("it draws on chest %d and does not know", there.box[i]); continue; }
        for (int q = 0; q < there.slots[i]; q++) if (cmp_stack(&there.in[i][q], &here.in[k][q])) CMP_DIFF("slot %d of chest %d around", q, there.box[i]);
    }
    /* what it looks into */
    const device *const dev = tp->open_device < MAX_DEVICES && t->devices[tp->open_device].used ? &t->devices[tp->open_device] : 0;
    const u32 box_ = tp->open_container < MAX_CONTAINERS ? tp->open_container : dev && dev->container < MAX_CONTAINERS ? dev->container : NONE32;
    if (box_ != NONE32) for (int i = 0; i < t->containers[box_].slots; i++) if (cmp_stack(&t->containers[box_].slot[i], &c->containers[box_].slot[i])) CMP_DIFF("slot %d of the open container %u", i, box_);
    if (dev) {
        const device *const b = &c->devices[tp->open_device];
        /* these run while one looks: told twenty times a second, and the way takes its time too. A furnace just lit
         * gains a twentieth of what it lacks every second (network.c): the copy is what it was 0.3 s ago at worst */
        const piece_def *const made = &t->c->pieces[t->pieces[dev->piece].def];
        const float heat_slack = maxf(maxf(fabsf(dev->temperature) * 0.03f, 5), (made->max_temperature * 1.1f - dev->temperature) * (0.3f / 20));
        if (fabsf(dev->stored - b->stored) > maxf(fabsf(dev->stored) * 0.02f, 1) || fabsf(dev->fuel - b->fuel) > 0.6f || fabsf(dev->temperature - b->temperature) > heat_slack || fabsf(dev->progress - b->progress) > 0.6f)
            CMP_DIFF("the open device %u: stored %g/%g, fuel %g/%g, heat %g/%g, progress %g/%g", tp->open_device, (double)dev->stored, (double)b->stored, (double)dev->fuel, (double)b->fuel, (double)dev->temperature, (double)b->temperature, (double)dev->progress, (double)b->progress);
        for (int i = 0; i < QUEUE_LEN; i++) {
            if (!dev->queue[i].count && !b->queue[i].count) continue;
            int in = 0;
            for (int k = 0; k < 6; k++) in += cmp_stack(&dev->queue[i].inputs[k], &b->queue[i].inputs[k]);
            if (dev->queue[i].count != b->queue[i].count || dev->queue[i].recipe != b->queue[i].recipe || dev->queue[i].who != b->queue[i].who || in) CMP_DIFF("queue %d of the open device", i);
        }
    }
    /* who is who: everybody in the world, the crews, whose base is whose, and oneself in full */
    const u32 self = person_of(t, me);
    if (person_of(c, me) != self) CMP_DIFF("it is person %u, and thinks %u", self, person_of(c, me));
    if (t->tick < c->tick || t->tick - c->tick > SIM_HZ) CMP_DIFF("tick %llu there, %llu here", (unsigned long long)t->tick, (unsigned long long)c->tick);
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        const u32 p = player_active(t, i) ? person_of(t, i) : NOBODY;
        if (p >= MAX_PEOPLE) continue;
        const person *const a = &t->people[p], *const b = &c->people[p];
        if (c->players[i].person != p || !b->used || b->slot != i || b->crew != a->crew || strcmp(a->name, b->name)) CMP_DIFF("player %u is person %u \"%s\" of crew %d; here person %u \"%s\" of crew %d in slot %d", i, p, a->name, a->crew, c->players[i].person, b->name, b->crew, b->slot);
    }
    for (int i = 0; i < MAX_CREWS; i++) if (t->crews[i].used != c->crews[i].used || (t->crews[i].used && memcmp(&t->crews[i], &c->crews[i], sizeof(crew)))) CMP_DIFF("crew %d \"%s\" with %d, here \"%s\" with %d", i, t->crews[i].name, t->crews[i].count, c->crews[i].name, c->crews[i].count);
    for (int i = 0; i < maxi(t->base_top, c->base_top); i++) {
        const base_state *const a = &t->bases[i], *const b = &c->bases[i];
        if (a->used != b->used || (a->used && (a->holder != b->holder || mini((int)a->pieces, 7) != (int)b->pieces))) CMP_DIFF("base %d: used %d/%d, holder %d/%d, pieces %u/%u", i, a->used, b->used, a->holder, b->holder, a->pieces, b->pieces);
    }
    if (self < MAX_PEOPLE) {
        const person *const a = &t->people[self], *const b = &c->people[self];
        if (a->crew != b->crew || a->invite != b->invite || a->invited != b->invited || a->rights != b->rights || a->grace_crew != b->grace_crew || a->grace_person != b->grace_person || a->grace_until != b->grace_until
            || a->pieces != b->pieces || a->devices != b->devices || a->joined != b->joined || a->unstuck != b->unstuck || tp->unstuck_at != cp->unstuck_at)
            CMP_DIFF("its own person: crew %d/%d, invite %d/%d, pieces %u/%u, machines %u/%u, unstuck at %llu/%llu", a->crew, b->crew, a->invite, b->invite, a->pieces, b->pieces, a->devices, b->devices, (unsigned long long)tp->unstuck_at, (unsigned long long)cp->unstuck_at);
        const crew *const k = a->crew ? &t->crews[a->crew - 1] : 0;
        for (int m = 0; k && m < k->count; m++) {
            const u32 p = k->member[m];
            if (!c->people[p].used || strcmp(c->people[p].name, t->people[p].name) || c->people[p].crew != a->crew) CMP_DIFF("person %u of its crew is \"%s\", here \"%s\"", p, t->people[p].name, c->people[p].name);
            if (p == k->founder && p != self && c->people[p].seen != t->people[p].seen) CMP_DIFF("its founder was last seen at %llu, here %llu", (unsigned long long)t->people[p].seen, (unsigned long long)c->people[p].seen);
        }
    }
    /* and nothing of what is nobody else's business: who was asked into which crew, and what those away left where */
    for (u32 p = 0; p < MAX_PEOPLE; p++) {
        const person *const b = &c->people[p];
        static const player none;
        if (p == self || !b->used) continue;
        if (b->invite || b->invited || b->grace_crew || b->grace_person || b->grace_until || b->rights || b->unstuck || b->joined || b->played || memcmp(&b->saved, &none, sizeof none)) CMP_DIFF("it knows more of person %u than it should", p);
    }
    return bad;
}
