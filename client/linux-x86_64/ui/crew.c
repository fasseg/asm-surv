/* Crews, locks and getting unstuck: the window beside the map, and what the crosshair says about whose things are whose.
 * Reads the sim (people, crews, piece owners) and asks its rules before offering anything. Nothing here without rules.online. */
#include "ui/crew.h"
#include "ui/online.h"
#include "ui/screens.h"
#include <stdio.h>
#include <string.h>

enum { ROW = 46 };
#define FOUNDER_GONE (14ull * 86400 * SIM_HZ)       /* people.c: after that a member may take the crew over */

static char new_name[NAME_SIZE];
static int typing;
static enum { ASK_NOTHING, ASK_LEAVE, ASK_REMOVE, ASK_HAND_OVER, ASK_UNSTUCK } ask;
static u32 ask_who;
/* Whom this founder has asked: the server tells nobody of invitations but the invited */
static struct { u32 person; u64 tick; } invited[CREW_SIZE];
static int invited_next;

static u32 my_person(void) { return me()->person; }
static const person *person_at(const sim *s, u32 i) { return i < MAX_PEOPLE && s->people[i].used ? &s->people[i] : 0; }
static int is_here(const sim *s, u32 i) { const person *p = person_at(s, i); return p && player_active(s, p->slot) && s->players[p->slot].person == i; }
static const crew *crew_of(const sim *s, const person *p) { return p && p->crew && p->crew <= MAX_CREWS && s->crews[p->crew - 1].used ? &s->crews[p->crew - 1] : 0; }
const char *person_name(const sim *s, u32 i) { const person *p = person_at(s, i); return p && p->name[0] ? p->name : i == my_person() ? online_player_name() : "Somebody"; }

static void order(crew_act act, u32 b) { app_cmd(CMD_CREW, act, b, 0); }

static int was_invited(const sim *s, u32 who) {
    for (int i = 0; i < CREW_SIZE; i++) if (invited[i].tick && invited[i].person == who && s->tick >= invited[i].tick && s->tick < invited[i].tick + 60 * SIM_HZ) return 1;
    return 0;
}

/* --- the window --- */

static void heading(float x, float y, float w, const char *text) {
    const float used = ui_head(x, y, 22, 0.08f, C_ACCENT, LEFT, text);
    ui_box((rect){ x + used + 14, y + 13, maxf(w - used - 14, 0), 1 }, C_LINE, 0);
}

static void no_crew(sim *s, float x, float y, float w) {
    const person *const mine = person_at(s, my_person());
    const crew *const from = mine && mine->invite && mine->invite <= MAX_CREWS && s->crews[mine->invite - 1].used ? &s->crews[mine->invite - 1] : 0;
    if (from) {
        ui_box((rect){ x, y, w, 118 }, RGBA(92, 66, 38, 150), 2);
        ui_box((rect){ x, y, 2, 118 }, C_ACCENT, 0);
        ui_text(x + 18, y + 12, 15, C_DIM, LEFT, "You are invited");
        ui_fit(x + 18, y + 32, w - 36, 22, C_TEXT, from->name);
        if (ui_button((rect){ x + 18, y + 70, 130, 36 }, "Join", 1)) order(CREW_ACCEPT, 0);
        if (ui_button((rect){ x + 158, y + 70, 130, 36 }, "No, thanks", 1)) order(CREW_DECLINE, 0);
        ui_textf(x + 306, y + 79, 15, C_DIM, LEFT, "Led by %s, %u of %d people", person_name(s, from->founder), from->count, CREW_SIZE);
        y += 140;
    }
    heading(x, y, w, "FOUND A CREW");
    y += ui_wrap(x, y + 40, w, 17, C_TEXT, "A crew shares its doors, crates and machines, and the right to build and take apart. Turrets and traps spare its members. Up to 16 people.") + 56;
    char clean[NAME_SIZE];
    const int ok = sim_name_clean(clean, new_name, NAME_SIZE) >= 3;
    const int enter = ui_field((rect){ x, y, minf(w - 150, 420), 40 }, new_name, sizeof new_name, &typing, "Name of the crew");
    if ((ui_button((rect){ x + minf(w - 150, 420) + 10, y, 130, 40 }, "Found it", ok) || enter) && ok) {
        sim_cmd c = { .kind = CMD_CREW, .a = CREW_CREATE };
        memcpy(c.text, clean, NAME_SIZE);
        app_command(&c);
        new_name[0] = 0; typing = 0;
    }
    ui_text(x, y + 48, 15, C_DIM, LEFT, "3 to 23 letters, no umlauts");
}

static void my_crew(sim *s, const crew *c, float x, float y, float w, float bottom) {
    static float at;
    const u32 mine = my_person();
    const int lead = c->founder == mine;
    const float head = ui_fit(x, y - 4, w - 200, 30, C_TEXT, c->name);
    ui_textf(x + head + 16, y + 6, 17, C_DIM, LEFT, "%u of %d", c->count, CREW_SIZE);
    if (ui_button((rect){ x + w - 150, y, 150, 36 }, "Leave", 1)) ask = ASK_LEAVE;
    const rect view = { x, y + 54, w, bottom - y - 54 };
    float ry = ui_scroll(view, &at, (float)c->count * ROW);
    for (int i = 0; i < c->count && i < CREW_SIZE; i++, ry += ROW) {
        const u32 who = c->member[i];
        const int here = is_here(s, who);
        const rect q = { x, ry, w - 14, ROW - 4 };
        ui_box(q, RGBA(255, 255, 255, ui_hover(q) ? 18 : i & 1 ? 8 : 4), 2);
        ui_box((rect){ x + 14, ry + 17, 8, 8 }, here ? C_GOOD : C_LINE, 4);
        const float used = ui_fit(x + 34, ry + 10, w * 0.4f, 18, who == mine ? C_ACCENT : here ? C_CREW : C_DIM, person_name(s, who));
        if (who == c->founder) ui_text(x + 34 + used + 12, ry + 12, 15, C_DIM, LEFT, "founder");
        if (who == mine) { ui_text(q.x + q.w - 16, ry + 11, 16, C_DIM, RIGHT, "you"); continue; }
        if (!here) ui_text(x + w * 0.56f, ry + 12, 15, C_DIM, LEFT, "away");
        if (lead) {
            if (ui_button((rect){ q.x + q.w - 206, ry + 5, 100, 32 }, "Hand over", 1)) { ask = ASK_HAND_OVER; ask_who = who; }
            if (ui_button((rect){ q.x + q.w - 100, ry + 5, 94, 32 }, "Remove", 1)) { ask = ASK_REMOVE; ask_who = who; }
        } else if (who == c->founder && !here && s->people[who].seen && s->tick > s->people[who].seen + FOUNDER_GONE) {
            if (ui_button((rect){ q.x + q.w - 156, ry + 5, 150, 32 }, "Take over", 1)) order(CREW_HAND_OVER, mine);
        }
    }
    ui_scroll_end();
}

/* Whoever is in the world and in no crew; the founder may ask them */
static void others(sim *s, const crew *c, float x, float y, float w, float bottom) {
    static float at;
    const int lead = c && c->founder == my_person(), spare = c && c->count < CREW_SIZE;
    int free = 0, n = 0;
    for (int i = 0; i < s->player_top; i++) if ((u32)i != g.me && player_active(s, (u32)i)) { const person *p = person_at(s, s->players[i].person); free += p && !p->crew; }
    heading(x, y, w, "WITHOUT A CREW");
    const rect view = { x, y + 42, w, bottom - y - 42 };
    if (!free) { ui_wrap(x, view.y, w, 17, C_DIM, "Nobody else here is without a crew."); return; }
    float ry = ui_scroll(view, &at, (float)free * ROW);
    for (int i = 0; i < s->player_top; i++) {
        const u32 who = s->players[i].person;
        const person *p = (u32)i != g.me && player_active(s, (u32)i) ? person_at(s, who) : 0;
        if (!p || p->crew) continue;
        const rect q = { x, ry, w - 14, ROW - 4 };
        ui_box(q, RGBA(255, 255, 255, ui_hover(q) ? 18 : n++ & 1 ? 8 : 4), 2);
        ui_fit(x + 14, ry + 10, q.w - 130, 18, C_TEXT, person_name(s, who));
        if (lead && (p->invite == s->people[my_person()].crew || was_invited(s, who))) ui_text(q.x + q.w - 14, ry + 12, 15, C_DIM, RIGHT, "asked");
        else if (lead && ui_button((rect){ q.x + q.w - 100, ry + 5, 94, 32 }, "Invite", spare)) {
            order(CREW_INVITE, who);
            invited[invited_next].person = who; invited[invited_next].tick = s->tick;
            invited_next = (invited_next + 1) % CREW_SIZE;
        }
        ry += ROW;
    }
    ui_scroll_end();
    if (c && !lead) ui_text(x, bottom + 6, 15, C_DIM, LEFT, "Only the founder invites.");
}

static void question(sim *s, rect r) {
    char title[80], text[320];
    const char *yes = "Yes";
    const char *const who = person_name(s, ask_who);
    switch (ask) {
    case ASK_LEAVE: snprintf(title, sizeof title, "Leave the crew?"); yes = "Leave";
        snprintf(text, sizeof text, "What you built in their bases stays theirs, and a bed you have there is lost. Your own base stays yours. For a minute you still get out through their doors."); break;
    case ASK_REMOVE: snprintf(title, sizeof title, "Remove %s?", who); yes = "Remove";
        snprintf(text, sizeof text, "What they built in your bases becomes yours. For a minute they still get out through your doors."); break;
    case ASK_HAND_OVER: snprintf(title, sizeof title, "Make %s the founder?", who); yes = "Hand over";
        snprintf(text, sizeof text, "Then they decide who comes and goes, and could remove you. Only they can give it back."); break;
    case ASK_UNSTUCK: snprintf(title, sizeof title, "Get out of here?"); yes = "Stand still";
        snprintf(text, sizeof text, "Stand still for 15 seconds without being hurt, and you are at the shore with all you carry. Not during a fight, and once in 30 minutes."); break;
    default: return;
    }
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 130), 0);
    const float w = 560, h = 236;
    const rect q = { r.x + (r.w - w) * 0.5f, r.y + (r.h - h) * 0.4f, w, h };
    ui_panel(q);
    ui_fit(q.x + 28, q.y + 24, w - 56, 24, C_TEXT, title);
    ui_wrap(q.x + 28, q.y + 66, w - 56, 17, C_TEXT, text);
    const int go = ui_button((rect){ q.x + 28, q.y + h - 62, 160, 40 }, yes, 1);
    if (go) {
        if (ask == ASK_LEAVE) order(CREW_LEAVE, 0);
        if (ask == ASK_REMOVE) order(CREW_REMOVE, ask_who);
        if (ask == ASK_HAND_OVER) order(CREW_HAND_OVER, ask_who);
        if (ask == ASK_UNSTUCK) { app_cmd(CMD_UNSTUCK, 0, 0, 0); g.win = WIN_NONE; }
    }
    if (go || ui_button((rect){ q.x + 200, q.y + h - 62, 160, 40 }, "Cancel", 1)) ask = ASK_NOTHING;
    ui_modal(0);
}

int crew_escape(void) { const int open = ask != ASK_NOTHING; ask = ASK_NOTHING; return open; }

void crew_draw(sim *s, rect r) {
    if (!s->rules.online) { g.win = WIN_NONE; return; }
    const crew *const c = crew_of(s, person_at(s, my_person()));
    const float x = r.x + 30, y = r.y + 28, left = r.w * 0.56f, rx = x + left + 40, rw = r.x + r.w - 30 - rx, foot = r.y + r.h - 130;
    if (!c && (ask == ASK_LEAVE || ask == ASK_REMOVE || ask == ASK_HAND_OVER)) ask = ASK_NOTHING;
    if (c) my_crew(s, c, x, y, left, r.y + r.h - 30); else no_crew(s, x, y, left);
    others(s, c, rx, y, rw, foot - 40);
    heading(rx, foot, rw, "STUCK?");
    if (ui_button((rect){ rx, foot + 42, 200, 40 }, "Get me out of here", !me()->unstuck_at && !me()->life.dead)) ask = ASK_UNSTUCK;
    question(s, r);
}

/* --- under the crosshair --- */

static int lockable(const sim *s, const piece *p) {
    const piece_def *d = &s->c->pieces[p->def];
    return d->shape == SHAPE_DOOR || d->device != DEVICE_NONE || d->slots;
}

const char *piece_refused(const sim *s, u32 at, char *text, size_t size) {
    if (!s->rules.online || at >= (u32)s->piece_top || !s->pieces[at].used || sim_may(s, g.me, at, RIGHT_CHANGE)) return 0;
    /* Its builder's no longer (or not yet told so): it stands in the base of somebody who is no friend of theirs */
    const u32 whose = piece_whose(s, at);
    snprintf(text, size, whose == s->pieces[at].owner ? "Belongs to %s" : "This is %s's ground", person_name(s, whose));
    return text;
}

const char *piece_locked(const sim *s, u32 at, char *text, size_t size) {
    const piece *p = &s->pieces[at];
    if (!s->rules.online || !lockable(s, p)) return 0;
    if (sim_may(s, g.me, at, RIGHT_USE) && (p->device == NONE16 || sim_may_open(s, g.me, p->device))) return 0;
    const u32 busy = p->device != NONE16 ? station_user(s, p->device) : NOBODY;
    if (sim_may(s, g.me, at, RIGHT_USE) && busy != NOBODY) snprintf(text, size, "In use by %s", person_name(s, busy));
    else snprintf(text, size, "Locked, belongs to %s", person_name(s, piece_whose(s, at)));
    return text;
}

static const char *const lock_names[LOCK_KINDS] = { "you and your crew", "only you", "everybody" };

const char *piece_lock_hint(const sim *s, char *text, size_t size) {
    const sim_target *t = &me()->target;
    if (!s->rules.online || t->kind != BODY_PIECE || target_far(t) || t->index >= (u32)s->piece_top) return 0;
    const piece *p = &s->pieces[t->index];
    if (!p->used || p->owner == NOBODY || p->lock >= LOCK_KINDS || !lockable(s, p) || !sim_may(s, g.me, t->index, RIGHT_LOCK)) return 0;
    snprintf(text, size, "L  Who may use it: %s", lock_names[p->lock]);
    return text;
}

void piece_lock_next(const sim *s) {
    char text[64];
    if (piece_lock_hint(s, text, sizeof text)) app_cmd(CMD_LOCK, me()->target.index, (u32)(s->pieces[me()->target.index].lock + 1) % LOCK_KINDS, 0);
}

/* --- news --- */

void crew_event(const sim *s, const sim_event *e) {
    if (e->kind == EV_LOCK) { if (e->id < LOCK_KINDS) hud_note(C_TEXT, "Who may use it now: %s", lock_names[e->id]); return; }
    const int self = (u32)e->value == my_person();
    const char *const name = e->text[0] ? e->text : person_name(s, (u32)e->value);
    switch (e->id) {
    case CREW_FOUNDED: hud_note(C_CREW, "Your crew: %s", name); break;
    case CREW_INVITED: hud_note(C_CREW, "You are invited to %s. Press O to answer", name); ui_beep(3); break;
    case CREW_JOINED: if (self) hud_note(C_CREW, "You are in the crew"); else hud_note(C_CREW, "%s joined your crew", name); break;
    case CREW_LEFT: if (self) hud_note(C_TEXT, "You left the crew"); else hud_note(C_TEXT, "%s left your crew", name); break;
    case CREW_REMOVED: if (self) hud_note(C_BAD, "You were removed from the crew"); else hud_note(C_TEXT, "%s was removed from your crew", name); break;
    case CREW_FOUNDER: if (self) hud_note(C_CREW, "The crew is yours to lead"); else hud_note(C_CREW, "%s leads your crew now", name); break;
    case CREW_ENDED: hud_note(C_TEXT, "The crew is no more"); break;
    default: break;
    }
}

void unstuck_draw(const sim *s) {
    const u64 end = me()->unstuck_at;
    if (!s->rules.online || end <= s->tick) return;
    const float left = (float)(end - s->tick) / SIM_HZ, cx = ui.w * 0.5f, y = ui.h * 0.5f + 118;
    ui_textf(cx, y, 18, C_TEXT, CENTER, "Stand still: %.0f s", (double)ceilf(left));
    ui_bar((rect){ cx - 110, y + 28, 220, 6 }, 1 - clampf(left / 15, 0, 1), C_ACCENT);
}
