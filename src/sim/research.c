/* The research tree: insight points, prerequisites, blueprints. */
#include "sim/sim.h"

/* Tier 1 covers the scrap era, each further tier one more. */
static int station_reaches(const sim *s, int wanted) {
    if (s->open_device >= MAX_DEVICES || !s->devices[s->open_device].used) return 0;
    const u32 at = s->devices[s->open_device].piece;
    if (at >= MAX_PIECES || !s->pieces[at].used || s->pieces[at].def >= s->c->piece_count) return 0;
    const piece_def *const d = &s->c->pieces[s->pieces[at].def];
    if (d->station != STATION_RESEARCH) return 0;
    if (maxi(d->station_tier, 1) < wanted) return 1;
    return d->power < 0 && s->devices[s->open_device].satisfied < 0.5f ? 3 : 2;
}

int research_can(const sim *s, int research, const char **why) {
    const char *reason = 0;
    if (research < 0 || research >= s->c->research_count) reason = "Unknown research";
    else {
        const research_def *const d = &s->c->research[research];
        const int station = d->era == ERA_STONE ? 2 : station_reaches(s, d->era);
        if (s->known[research] == 1) reason = "Already known";
        else if (d->blueprint_only && s->known[research] != 2) reason = "Needs a blueprint";
        else {
            for (int i = 0; i < d->prereq_count && i < 4; i++)
                if (d->prereqs[i] < s->c->research_count && s->known[d->prereqs[i]] != 1) reason = "Something else has to be researched first";
            if (!reason && !station) reason = "Needs a research station";
            if (!reason && station == 3) reason = "The research station has no power";
            if (!reason && station == 1) reason = "Needs a better research station";
            if (!reason && s->known[research] != 2 && s->insight < d->cost) reason = "Not enough insight";
        }
    }
    if (why) *why = reason ? reason : "";
    return !reason;
}

void research_command(sim *s, const sim_cmd *cmd) {
    const char *why;
    if (cmd->a >= MAX_RESEARCH) return;
    if (!research_can(s, (int)cmd->a, &why)) { sim_message(s, "%s", why); return; }
    if (s->known[cmd->a] != 2) s->insight -= s->c->research[cmd->a].cost;
    s->known[cmd->a] = 1;
    sim_emit(s, EV_RESEARCHED, s->player.body.pos, cmd->a, (u16)cmd->a, 1);
}

int research_learn(sim *s, u32 slot) {
    item_stack *const st = slot_ptr(s, slot);
    if (!st || stack_empty(st) || s->c->items[st->item].kind != ITEM_BLUEPRINT) return 0;
    const u16 r = s->c->items[st->item].teaches;
    if (r >= s->c->research_count) return 0;
    if (s->known[r]) { sim_message(s, "Nothing new in this blueprint"); return 0; }
    s->known[r] = 2;
    st->count--;
    if (!st->count) *st = EMPTY_STACK;
    sim_message(s, "Blueprint: %s can now be researched for free", s->c->research[r].name);
    return 1;
}
