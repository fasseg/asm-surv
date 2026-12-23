#include "net/admin.h"
#include <stdio.h>
#include <stdlib.h>

enum { ARGS = 8 };

/* Words, and "words in quotes". The line came from outside: nothing in it is trusted to be short or sane */
static int split(char *line, const char **argv) {
    int argc = 0;
    for (char *p = line; *p && argc < ARGS;) {
        while (*p == ' ') p++;
        if (!*p) break;
        const int quoted = *p == '"';
        if (quoted) p++;
        argv[argc++] = p;
        while (*p && (quoted ? *p != '"' : *p != ' ')) p++;
        if (*p) *p++ = 0;
    }
    return argc;
}
static int number(int argc, const char **argv, int i, float fallback, float *out) {
    *out = fallback;
    if (i >= argc) return 1;
    char *end;
    *out = strtof(argv[i], &end);
    return !*end && end != argv[i] && isfinite(*out);
}
static int one_of(const char *const *names, int n, const char *text) { for (int i = 0; i < n; i++) if (!strcmp(names[i], text)) return i; return -1; }

/* The parts its recipe asks for */
static void fit_parts(const content *c, item_stack *st) {
    for (int r = 0, n = 0; r < c->recipe_count && !n; r++) {
        const recipe_def *d = &c->recipes[r];
        if (!d->assembles || d->outputs[0].item != st->item) continue;
        for (int i = 0; i < d->input_count; i++) {
            const int part = d->inputs[i].item;
            if (part == NONE16 || c->items[part].kind != ITEM_PART) continue;
            for (int k = 0; k < d->inputs[i].count && n < STACK_PARTS; k++) st->parts[n++] = (part_ref){ (u16)part, c->items[part].material, st->quality };
        }
    }
}
static void move_to(sim *s, player *p, vec3 at) {
    at.x = clampf(at.x, -WORLD_HALF + 5, WORLD_HALF - 5); at.z = clampf(at.z, -WORLD_HALF + 5, WORLD_HALF - 5);
    at.y = maxf(terrain_height(s->ground, at.x, at.z), SEA_LEVEL - 1) + 0.3f;
    ray_hit hit;
    if (phys_raycast(s->phys, v3(at.x, at.y + 80, at.z), v3(0, -1, 0), 90, BODY_SOLID, PHYS_NONE, &hit)) at.y = hit.pos.y + 0.1f;
    p->body.pos = at;
    p->body.vel = v3(0, 0, 0);
}

int admin_run(sim *s, u32 who, const char *text, char *reply, size_t size, sim_cmd *cmd) {
    static const char *const weather_ids[WEATHER_KIND_COUNT] = { "clear", "overcast", "rain", "acid", "dust", "heat", "blizzard", "flood" };
    static const char *const season_ids[SEASON_COUNT] = { "thaw", "scorch", "storm", "frost" };
    static const char *const link_ids[] = { "power", "water", "items" };
    const content *const c = s->c;
    char line[256];
    const char *argv[ARGS] = { 0 };
    snprintf(line, sizeof line, "%s", text);
    const int argc = split(line, argv);
    reply[0] = 0;
    if (!argc || who >= MAX_PLAYERS || !s->players[who].used) return 0;
    player *const p = &s->players[who];
    const char *const name = argv[0];
    float n[6] = { 0 };
    #define SAY(...) (snprintf(reply, size, __VA_ARGS__), 1)
    #define NUM(i, k, fallback) if (!number(argc, argv, k, fallback, &n[i])) return SAY("'%s' is not a number", argv[k])
    #define TOGGLE(word, field, what) if (!strcmp(name, word)) { NUM(0, 1, !(field)); (field) = n[0] > 0; return SAY("%s %s", what, (field) ? "on" : "off"); }
    TOGGLE("god", p->cheats.god, "god mode") TOGGLE("noclip", p->cheats.noclip, "noclip") TOGGLE("build.free", p->cheats.build_free, "free building") TOGGLE("craft.free", p->cheats.craft_free, "free crafting")
    TOGGLE("ai.freeze", s->cheats.no_ai, "creatures frozen") TOGGLE("weather.freeze", s->cheats.no_weather, "weather frozen")
    if (!strcmp(name, "give")) {
        const int item = argc > 1 ? content_find_item(c, argv[1]) : -1;
        if (item < 0) return SAY("give <item> [count] [quality]");
        NUM(0, 2, 1); NUM(1, 3, 60);
        int left = clampi((int)n[0], 1, 10000), given = 0;
        const int max = maxi(c->items[item].stack_max, 1);
        while (left > 0) {
            const int k = mini(left, max);
            item_stack st = stack_make(c, item, k, clampi((int)n[1], 0, 100));
            fit_parts(c, &st);
            item_stats v;
            stack_stats(c, &st, &v);
            if (v.v[STAT_durability] > 0) st.durability = (u16)v.v[STAT_durability];
            if (c->items[item].attack >= ATTACK_BOW && v.v[STAT_magazine] > 0) st.charge = (u16)v.v[STAT_magazine];
            const int kept = player_give(s, who, st);
            given += kept;
            if (kept < k) return SAY("the bag is full: %d given", given);
            left -= k;
        }
        return SAY("%d %s", given, c->items[item].id);
    }
    if (!strcmp(name, "spawn")) {
        const int def = argc > 1 ? content_find_creature(c, argv[1]) : -1;
        if (def < 0) return SAY("spawn <creature> [count] [raid]");
        NUM(0, 2, 1); NUM(1, 3, 0);
        const int count = clampi((int)n[0], 1, 60);
        for (int i = 0; i < count; i++) {
            vec3 at = v3_mad(p->body.pos, look_dir(p->yaw + ((float)i - (float)count * 0.5f) * 0.15f, 0), 8);
            at.y = terrain_height(s->ground, at.x, at.z);
            if (creature_spawn(s, def, at, n[1] > 0) < 0) return SAY("too many creatures");
        }
        return SAY("%d %s", count, c->creatures[def].id);
    }
    if (!strcmp(name, "tp")) {
        const world_layout *const l = s->layout;
        if (argc < 2) return SAY("tp <place 0-%d> | <x> <z> [y]", l->poi_count - 1);
        NUM(0, 1, 0); NUM(1, 2, 0); NUM(2, 3, 0);
        if (argc == 2) {
            const int i = (int)n[0];
            if (i < 0 || i >= l->poi_count) return SAY("there are %d places", l->poi_count);
            move_to(s, p, v3(l->pois[i].pos.x + l->pois[i].radius * 0.8f, 0, l->pois[i].pos.z + l->pois[i].radius * 0.8f));
        } else {
            move_to(s, p, v3(n[0], 0, n[1]));
            if (argc > 3) p->body.pos.y = clampf(n[2], -100, 2000);         /* under a roof */
        }
        return SAY("at %.0f %.0f", (double)p->body.pos.x, (double)p->body.pos.z);
    }
    if (!strcmp(name, "time")) {
        if (argc > 1) {
            NUM(0, 1, 12);
            double add = (double)(clampf(n[0], 0, 24) / 24 - day_fraction(s->time));
            if (add < 0) add += 1;
            s->time += add * (double)DAY_SECONDS;
        }
        return SAY("day %d, %.2f h", day_index(s->time) + 1, (double)day_fraction(s->time) * 24);
    }
    if (!strcmp(name, "weather")) {
        const int k = argc > 1 ? one_of(weather_ids, WEATHER_KIND_COUNT, argv[1]) : -1;
        if (k >= 0) { NUM(0, 2, 300); weather_force(&s->weather, (weather_kind)k, clampf(n[0], 1, 86400)); }
        return SAY("%s, %.0f%%, %.0f s left", weather_ids[s->weather.kind], (double)s->weather.intensity * 100, (double)s->weather.remaining);
    }
    if (!strcmp(name, "season")) {
        const int k = argc > 1 ? one_of(season_ids, SEASON_COUNT, argv[1]) : -1;
        if (k >= 0) s->time += (double)((k - day_index(s->time) / SEASON_DAYS % SEASON_COUNT + SEASON_COUNT) % SEASON_COUNT * SEASON_DAYS) * (double)DAY_SECONDS;
        return SAY("%s", season_ids[day_index(s->time) / SEASON_DAYS % SEASON_COUNT]);
    }
    if (!strcmp(name, "research")) {
        if (argc > 1 && !strcmp(argv[1], "all")) { memset(p->known, 1, (size_t)c->research_count); return SAY("you know everything"); }
        const int i = argc > 1 ? content_find_research(c, argv[1]) : -1;
        if (i < 0) return SAY("research all | <id>");
        p->known[i] = 1;
        return SAY("%s known", c->research[i].id);
    }
    if (!strcmp(name, "looks")) {
        if (argc > 1) {
            char *end;
            const unsigned long v = strtoul(argv[1], &end, 0);
            if (*end || end == argv[1] || argv[1][0] == '-' || v > 0xffffffffu) return SAY("looks [number], 0 for your own");
            p->look = v ? look_make(look_of((u32)v)) : 0;
            person_look(p);
        }
        return SAY("looks %u", p->look);
    }
    if (!strcmp(name, "insight")) { NUM(0, 1, 100); p->insight = (u32)clampf((float)p->insight + n[0], 0, 1e6f); return SAY("%u insight", p->insight); }
    if (!strcmp(name, "heal")) {
        survival *const l = &p->life;
        l->health = l->stamina = l->food = l->water = 100;
        l->toxicity = l->radiation = l->bleeding = l->infection = l->wetness = 0;
        l->fracture = 0;
        l->body_temp = 37;
        return SAY("healed");
    }
    if (!strcmp(name, "kill")) {
        if (argc > 1 && !strcmp(argv[1], "me")) { player_hurt(s, who, 1000, p->body.pos, HARM_NONE); return SAY("dead"); }
        int count = 0;
        for (u32 i = 0; i < MAX_CREATURES; i++) if (s->creatures[i].used && s->creatures[i].mode != CM_DEAD) { creature_damage(s, i, 1e6f, DMG_EXPLOSIVE, p->body.pos, who); count++; }
        return SAY("%d creatures", count);
    }
    if (!strcmp(name, "raid")) { NUM(0, 1, 20); raid_start(s, who, clampf(n[0], 1, 200)); return SAY("a raid of %.0f", (double)clampf(n[0], 1, 200)); }
    if (!strcmp(name, "climate")) { NUM(0, 1, 0); s->climate_stage = (u8)clampi((int)n[0], 0, 5); return SAY("climate station at %d", s->climate_stage); }
    if (!strcmp(name, "place")) {
        const int def = argc > 1 ? content_find_piece(c, argv[1]) : -1;
        if (def < 0) return SAY("place <piece> [x y z] [degrees], relative to the player");
        NUM(0, 2, 0); NUM(1, 3, 0); NUM(2, 4, -4); NUM(3, 5, 0);
        for (int i = 0; i < 3; i++) n[i] = clampf(n[i], -200, 200);
        /* trusted: the console builds where the hand does not reach */
        *cmd = (sim_cmd){ .kind = CMD_BUILD, .who = (u8)who, .trusted = 1, .a = (u32)def, .pos = v3_add(p->body.pos, v3(n[0], n[1], n[2])), .yaw = remainderf(n[3], 360) * PI_F / 180, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } };
        snprintf(reply, size, "%s", c->pieces[def].id);
        return 2;
    }
    if (!strcmp(name, "connect")) {
        if (argc < 3) return SAY("connect <device> <device> [power|water|items]");
        NUM(0, 1, 0); NUM(1, 2, 0);
        const int kind = argc > 3 ? maxi(one_of(link_ids, 3, argv[3]), 0) : 0;
        if (n[0] < 0 || n[1] < 0 || n[0] >= MAX_DEVICES || n[1] >= MAX_DEVICES || !s->devices[(int)n[0]].used || !s->devices[(int)n[1]].used) return SAY("no such device");
        *cmd = (sim_cmd){ .kind = CMD_LINK, .who = (u8)who, .trusted = 1, .a = (u32)n[0], .b = (u32)n[1], .n = (u32)kind, .slots = { NONE16, NONE16, NONE16, NONE16, NONE16, NONE16 } };
        snprintf(reply, size, "linked");
        return 2;
    }
    #undef SAY
    #undef NUM
    #undef TOGGLE
    return 0;
}
