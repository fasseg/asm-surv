/* Console commands that look into or change the running game. */
#include "app/commands.h"
#include "ui/online.h"
#include "ui/screens.h"
#include "world/caves.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define NEED_GAME if (!g.s) { console_print("start a game first"); return; }

static int number(int argc, const char **argv, int i, float fallback, float *out) {
    *out = fallback;
    if (i >= argc) return 1;
    char *end;
    *out = strtof(argv[i], &end);
    if (*end || !isfinite(*out)) { console_print("'%s' is not a number", argv[i]); return 0; }
    return 1;
}
#define NUMBER(name, i, fallback) float name; if (!number(argc, argv, i, fallback, &name)) return

/* --- argument completion --- */
#define COMPLETE(fn, count, id) static int fn(int i, const char **out) { if (i >= (count)) return 0; *out = (id); return 1; }
COMPLETE(items_list, g.c.item_count, g.c.items[i].id)
COMPLETE(creatures_list, g.c.creature_count, g.c.creatures[i].id)
COMPLETE(research_list, g.c.research_count, g.c.research[i].id)
COMPLETE(pieces_list, g.c.piece_count, g.c.pieces[i].id)
static const char *const weather_ids[WEATHER_KIND_COUNT] = { "clear", "overcast", "rain", "acid", "dust", "heat", "blizzard", "flood" };
COMPLETE(weather_list, WEATHER_KIND_COUNT, weather_ids[i])
static const char *const season_ids[SEASON_COUNT] = { "thaw", "scorch", "storm", "frost" };
COMPLETE(season_list, SEASON_COUNT, season_ids[i])
static const char *const window_ids[] = { "none", "inventory", "craft", "research", "map", "build", "station", "crew", "pause", "settings", "load", "new", "help", "online", "players" };
COMPLETE(window_list, (int)COUNT(window_ids), window_ids[i])

static int one_of(const char *const *names, int n, const char *s) { for (int i = 0; i < n; i++) if (!strcmp(names[i], s)) return i; return -1; }

/* --- cheats --- */
/* The parts its recipe asks for */
static void fit_parts(item_stack *st) {
    for (int r = 0, n = 0; r < g.c.recipe_count && !n; r++) {
        const recipe_def *d = &g.c.recipes[r];
        if (!d->assembles || d->outputs[0].item != st->item) continue;
        for (int i = 0; i < d->input_count; i++) {
            const int part = d->inputs[i].item;
            if (part == NONE16 || g.c.items[part].kind != ITEM_PART) continue;
            for (int k = 0; k < d->inputs[i].count && n < STACK_PARTS; k++) st->parts[n++] = (part_ref){ (u16)part, g.c.items[part].material, st->quality };
        }
    }
}
static void c_give(int argc, const char **argv) {
    NEED_GAME
    if (argc < 2) { console_print("give <item> [count] [quality]"); return; }
    const int item = content_find_item(&g.c, argv[1]);
    if (item < 0) { console_print("no item '%s'", argv[1]); return; }
    NUMBER(n, 2, 1); NUMBER(q, 3, 60);
    int left = clampi((int)n, 1, 10000);
    const int max = maxi(g.c.items[item].stack_max, 1);
    while (left > 0) {
        const int k = mini(left, max);
        item_stack st = stack_make(&g.c, item, k, clampi((int)q, 0, 100));
        fit_parts(&st);
        item_stats v;
        stack_stats(&g.c, &st, &v);
        if (v.v[STAT_durability] > 0) st.durability = (u16)v.v[STAT_durability];
        if (g.c.items[item].attack >= ATTACK_BOW && v.v[STAT_magazine] > 0) st.charge = (u16)v.v[STAT_magazine];
        if (player_give(g.s, g.me, st) < k) { console_print("the bag is full"); break; }
        left -= k;
    }
}
static void c_spawn(int argc, const char **argv) {
    NEED_GAME
    const int def = argc > 1 ? content_find_creature(&g.c, argv[1]) : -1;
    if (def < 0) { console_print("spawn <creature> [count] [raid]"); return; }
    NUMBER(n, 2, 1); NUMBER(raid, 3, 0);
    for (int i = 0; i < clampi((int)n, 1, 60); i++) {
        vec3 at = v3_mad(me()->body.pos, look_dir(g.yaw + ((float)i - n * 0.5f) * 0.15f, 0), 8);
        at.y = terrain_floor(g.s->ground, at);
        if (creature_spawn(g.s, def, at, raid > 0) < 0) { console_print("too many creatures"); return; }
    }
}
/* Cheats of the body and the hands are the local player's, those of the world are everybody's */
#define TOGGLE(fn, where, field, name) static void fn(int argc, const char **argv) { NEED_GAME NUMBER(v, 1, !where.field); where.field = v > 0; console_print("%s %s", name, v > 0 ? "on" : "off"); }
TOGGLE(c_god, me()->cheats, god, "god mode") TOGGLE(c_noclip, me()->cheats, noclip, "noclip") TOGGLE(c_build_free, me()->cheats, build_free, "free building") TOGGLE(c_craft_free, me()->cheats, craft_free, "free crafting")
TOGGLE(c_no_ai, g.s->cheats, no_ai, "creatures frozen") TOGGLE(c_no_weather, g.s->cheats, no_weather, "weather frozen")

static void move_to(vec3 at) {
    at.y = maxf(terrain_height(g.s->ground, at.x, at.z), SEA_LEVEL - 1) + 0.3f;
    ray_hit hit;
    if (phys_raycast(g.s->phys, v3(at.x, at.y + 80, at.z), v3(0, -1, 0), 90, BODY_SOLID, PHYS_NONE, &hit)) at.y = hit.pos.y + 0.1f;
    me()->body.pos = at;
    me()->body.vel = v3(0, 0, 0);
}
static void c_tp(int argc, const char **argv) {
    NEED_GAME
    const world_layout *l = g.s->layout;
    if (argc < 2) { for (int i = 0; i < l->poi_count; i++) console_print("%2d  %-18s %6.0f %6.0f  %s", i, poi_name((world_map)g.s->ground->map, (poi_kind)l->pois[i].kind), (double)l->pois[i].pos.x, (double)l->pois[i].pos.z, biome_names[l->pois[i].biome]); return; }
    NUMBER(a, 1, 0); NUMBER(b, 2, 0);
    if (argc == 2) {
        const int i = (int)a;
        if (i < 0 || i >= l->poi_count) { console_print("there are %d places", l->poi_count); return; }
        const poi *p = &l->pois[i];
        move_to(v3(p->pos.x + p->radius * 0.8f, 0, p->pos.z + p->radius * 0.8f));
        g.yaw = atan2f(p->radius, p->radius);
        g.pitch = 0;
        return;
    }
    move_to(v3(clampf(a, -WORLD_HALF + 5, WORLD_HALF - 5), 0, clampf(b, -WORLD_HALF + 5, WORLD_HALF - 5)));
    if (argc > 3) { NUMBER(y, 3, 0); me()->body.pos.y = y; }      /* under a roof */
}
static void c_cave(int argc, const char **argv) {
    NEED_GAME
    const terrain *t = g.s->ground;
    NUMBER(i, 1, -1); NUMBER(out, 2, 3); NUMBER(side, 3, 0); NUMBER(up, 4, 0); NUMBER(turn, 5, 0); NUMBER(pitch, 6, 0);
    if (argc < 2 || i < 0 || (int)i >= t->cave_count) {
        for (int k = 0; k < t->cave_count; k++) console_print("%2d  %-18s %6.0f %6.0f %6.1f", k, cave_shape_of(&t->caves[k])->model, (double)t->caves[k].pos.x, (double)t->caves[k].pos.z, (double)t->caves[k].pos.y);
        if (!t->cave_count) console_print("no caves here");
        return;
    }
    const cave *c = &t->caves[(int)i];
    vec3 at = v3_add(c->pos, yaw_rotate(v3(side, up, out), c->yaw));
    if (argc < 5) at.y = (out < 0 ? c->pos.y : terrain_height(t, at.x, at.z)) + 0.1f;
    me()->body.pos = at;
    me()->body.vel = v3(0, 0, 0);
    g.yaw = c->yaw + (out > 0 ? atan2f(side, out) : 0) + turn * PI_F / 180;
    g.pitch = (out > 0 ? atan2f(c->pos.y - at.y - 0.4f, hypotf(side, out)) : 0) + pitch * PI_F / 180;
}
static void c_cave_air(int argc, const char **argv) { NUMBER(on, 1, 1); scene_hollows(on > 0); console_print("the ground over the caves is %s", on > 0 ? "open" : "whole"); }
static void c_time(int argc, const char **argv) {
    NEED_GAME
    if (argc < 2) { console_print("day %d, %.2f h", day_index(g.s->time) + 1, (double)day_fraction(g.s->time) * 24); return; }
    NUMBER(h, 1, 12);
    double add = (double)(h / 24 - day_fraction(g.s->time));
    if (add < 0) add += 1;
    g.s->time += add * (double)DAY_SECONDS;
    eng_gfx_reset_history();
}
static void c_weather(int argc, const char **argv) {
    NEED_GAME
    const int k = argc > 1 ? one_of(weather_ids, WEATHER_KIND_COUNT, argv[1]) : -1;
    if (k < 0) { console_print("now %s, %.0f%%, %.0f s left, wind %.1f m/s", weather_names[g.s->weather.kind], (double)g.s->weather.intensity * 100, (double)g.s->weather.remaining, (double)g.s->weather.wind); return; }
    NUMBER(sec, 2, 300);
    weather_force(&g.s->weather, (weather_kind)k, sec);
}
static void c_season(int argc, const char **argv) {
    NEED_GAME
    const int k = argc > 1 ? one_of(season_ids, SEASON_COUNT, argv[1]) : -1;
    if (k < 0) { console_print("%s", season_names[g.s->weather.season]); return; }
    const int day = day_index(g.s->time), now = day / SEASON_DAYS % SEASON_COUNT;
    g.s->time += (double)((k - now + SEASON_COUNT) % SEASON_COUNT * SEASON_DAYS) * (double)DAY_SECONDS;
}
static void c_research(int argc, const char **argv) {
    NEED_GAME
    if (argc > 1 && !strcmp(argv[1], "all")) { memset(me()->known, 1, (size_t)g.c.research_count); console_print("you know everything"); return; }
    const int i = argc > 1 ? content_find_research(&g.c, argv[1]) : -1;
    if (i < 0) console_print("research all | <id>"); else me()->known[i] = 1;
}
static void c_insight(int argc, const char **argv) { NEED_GAME NUMBER(n, 1, 100); me()->insight = (u32)clampf((float)me()->insight + n, 0, 1e6f); }
static void c_heal(int argc, const char **argv) {
    NEED_GAME (void)argc; (void)argv;
    survival *l = &me()->life;
    l->health = l->stamina = l->food = l->water = 100;
    l->toxicity = l->radiation = l->bleeding = l->infection = l->wetness = 0;
    l->fracture = 0;
    l->body_temp = 37;
}
static void c_kill(int argc, const char **argv) {
    NEED_GAME
    if (argc > 1 && !strcmp(argv[1], "me")) { player_hurt(g.s, g.me, 1000, me()->body.pos, HARM_NONE); return; }
    int n = 0;
    for (u32 i = 0; i < MAX_CREATURES; i++) if (g.s->creatures[i].used && g.s->creatures[i].mode != CM_DEAD) { creature_damage(g.s, i, 1e6f, DMG_EXPLOSIVE, me()->body.pos, g.me); n++; }
    console_print("%d creatures", n);
}
/* A blow from a side, to see how it is taken */
static void c_hurt(int argc, const char **argv) {
    NEED_GAME
    static const char *const sides[4] = { "front", "right", "back", "left" };
    const int side = argc > 1 ? one_of(sides, 4, argv[1]) : 0;
    NUMBER(points, 2, 5);
    if (side < 0) { console_print("hurt [front|right|back|left] [points]"); return; }
    const float yaw = me()->yaw - (float)side * PI_F / 2;
    player_hurt(g.s, g.me, clampf(points, 0, 1000), v3_add(me()->body.pos, v3_mul(look_dir(yaw, 0), 2)), HARM_NONE);
}
static void c_raid(int argc, const char **argv) { NEED_GAME NUMBER(n, 1, 20); raid_start(g.s, g.me, clampf(n, 1, 200)); }
static void c_climate(int argc, const char **argv) { NEED_GAME NUMBER(n, 1, 0); g.s->climate_stage = (u8)clampi((int)n, 0, 5); }
static void c_place(int argc, const char **argv) {
    NEED_GAME
    const int def = argc > 1 ? content_find_piece(&g.c, argv[1]) : -1;
    if (def < 0) { console_print("place <piece> [x y z] [degrees], relative to the player"); return; }
    NUMBER(x, 2, 0); NUMBER(y, 3, 0); NUMBER(z, 4, -4); NUMBER(deg, 5, 0);
    /* trusted: the console builds where the hand does not reach */
    sim_cmd cmd = { .kind = CMD_BUILD, .trusted = 1, .a = (u32)def, .pos = v3_add(me()->body.pos, v3(x, y, z)), .yaw = deg * PI_F / 180 };
    app_command(&cmd);
}

/* Models without a body, for looking at them */
static void c_show_model(int argc, const char **argv) {
    static vis shown[128]; static int count; static const sim *of;
    if (argc < 2) { if (of == g.s) for (int i = 0; i < count; i++) vis_free(shown + i); count = 0; return; }
    NEED_GAME
    if (of != g.s) of = g.s, count = 0;
    const int m = content_find_model(&g.c, argv[1]);
    if (m < 0 || count == COUNT(shown)) { console_print("show.model <model> [x y z] [degrees], relative to the player"); return; }
    NUMBER(x, 2, 0); NUMBER(y, 3, 0); NUMBER(z, 4, -4); NUMBER(deg, 5, 0);
    vec3 at = v3_add(me()->body.pos, v3(x, 0, z)); at.y = terrain_floor(g.s->ground, at) + y;
    shown[count++] = vis_create_content(m, at, deg * PI_F / 180, 1, 0x80ffffffu);
}

static void c_crowd(int argc, const char **argv) {
    NEED_GAME
    NUMBER(n, 1, 40);
    NUMBER(seed, 2, 0);
    if (argc < 4) { scene_crowd_gear(0, NONE16); scene_crowd((int)n, (u32)seed); return; }
    /* Named clothes, or in every slot what gives the engine most to do */
    const content *c = &g.c;
    u16 gear[WEAR_COUNT], held = NONE16;
    memset(gear, 0xff, sizeof gear);
    if (!strcmp(argv[3], "heavy")) {
        u32 most[WEAR_COUNT] = { 0 };
        for (int i = 0; i < c->item_count; i++) {
            const item_def *d = &c->items[i];
            const u32 size = d->wear < WEAR_COUNT && d->model != NONE16 ? assets_skinned(g_assets.model_of[d->model]) : 0;
            if (size > (d->wear < WEAR_COUNT ? most[d->wear] : 0)) { most[d->wear] = size; gear[d->wear] = (u16)i; }
        }
    } else for (int i = 3; i < argc; i++) {
        const int hold = !strcmp(argv[i], "hold") && i + 1 < argc;      /* what one wears can also be in the hand */
        const int item = content_find_item(c, argv[i += hold]);
        if (item < 0) { console_print("no item '%s'", argv[i]); return; }
        if (c->items[item].wear < WEAR_COUNT && !hold) gear[c->items[item].wear] = (u16)item; else held = (u16)item;
    }
    for (int i = 0; i < WEAR_COUNT; i++) if (gear[i] != NONE16) log_msg("crowd: %s %s", wear_slot_names[i], c->items[gear[i]].id);
    scene_crowd_gear(gear, held);
    scene_crowd((int)n, (u32)seed);
}
static void c_pool(int argc, const char **argv) { (void)argc; (void)argv; vis_pool_print(); scene_crowd_print(); }
static void c_pool_churn(int argc, const char **argv) {
    NEED_GAME
    NUMBER(n, 1, 0);
    NUMBER(seed, 2, 0);
    vis_pool_churn((int)n, (u32)seed);
}

static void c_connect(int argc, const char **argv) {
    NEED_GAME
    static const char *const kinds[] = { "power", "water", "items" };
    if (argc < 3) { console_print("connect <device> <device> [power|water|items], numbers as in net.dump"); return; }
    NUMBER(a, 1, 0); NUMBER(b, 2, 0);
    int kind = 0;
    for (int i = 0; argc > 3 && i < 3; i++) if (!strcmp(argv[3], kinds[i])) kind = i;
    if (a < 0 || b < 0 || a >= MAX_DEVICES || b >= MAX_DEVICES || !g.s->devices[(int)a].used || !g.s->devices[(int)b].used) { console_print("no such device"); return; }
    sim_cmd cmd = { .kind = CMD_LINK, .trusted = 1, .a = (u32)a, .b = (u32)b, .n = kind };
    app_command(&cmd);
}

/* --- looking inside --- */
static void c_inspect(int argc, const char **argv) {
    NEED_GAME (void)argc; (void)argv;
    const sim *s = g.s;
    const sim_target *t = &me()->target;
    static const char *const kinds[] = { "nothing", "ground", "prop", "piece", "node", "creature", "player", "container", "drop" };
    console_print("%s %u at %.2f %.2f %.2f, %.1f m", kinds[t->kind], t->index, (double)t->pos.x, (double)t->pos.y, (double)t->pos.z, (double)t->distance);
    if (t->kind == BODY_PIECE) {
        const piece *p = &s->pieces[t->index];
        console_print("  %s  hp %.0f/%.0f  stability %.2f  open %d  on %d", g.c.pieces[p->def].id, (double)p->hp, (double)g.c.pieces[p->def].hp, (double)p->stability, p->open, p->on);
        if (p->device != NONE16) {
            const device *d = &s->devices[p->device];
            console_print("  device %u %s  active %d  satisfied %.2f  stored %.1f Wh  water %.1f l  %.0f C  fuel %.0f s", p->device, device_names[d->kind], d->active, (double)d->satisfied, (double)d->stored, (double)d->water_stored, (double)d->temperature, (double)d->fuel);
        }
    } else if (t->kind == BODY_CREATURE) {
        static const char *const modes[] = { "idle", "wander", "alert", "chase", "attack", "flee", "search", "raid", "dead" };
        const creature *k = &s->creatures[t->index];
        console_print("  %s  hp %.0f  %s  timer %.1f  group %u", g.c.creatures[k->def].id, (double)k->hp, modes[k->mode], (double)k->timer, k->group);
    } else if (t->kind == BODY_NODE) console_print("  %s  hp %.0f", g.c.nodes[s->layout->nodes[t->index].type].id, (double)s->nodes[t->index].hp);
    else if (t->kind == BODY_PROP) console_print("  %s", g.c.models[s->layout->props[t->index].model].id);
}
static void c_net_dump(int argc, const char **argv) {
    NEED_GAME (void)argc; (void)argv;
    for (int i = 0; i < g.s->device_top; i++) {
        const device *d = &g.s->devices[i];
        if (!d->used) continue;
        console_print("%4d %-14s power net %u water net %u  active %d  %.2f  %.1f Wh  %.1f l", i, device_names[d->kind], d->power_net, d->water_net, d->active, (double)d->satisfied, (double)d->stored, (double)d->water_stored);
    }
    int n = 0;
    for (int i = 0; i < g.s->link_top; i++) n += g.s->links[i].used;
    console_print("%d links", n);
}
static void c_prof(int argc, const char **argv) {
    (void)argc; (void)argv;
    eng_pass_time t[20];
    const u32 n = eng_pass_times(t, 20);
    float sum = 0;
    for (u32 i = 0; i < n; i++) { console_print("%-8.8s %6.2f ms", t[i].name, (double)t[i].ms); if (i) sum += t[i].ms; }
    console_print("GPU      %6.2f ms, %u instances", (double)sum, vis_used());
}
static void c_mem(int argc, const char **argv) {
    (void)argc; (void)argv;
    const struct mallinfo2 m = mallinfo2();
    console_print("heap %.1f MB in use, %.1f MB mapped; simulation %.1f MB, terrain %.1f MB", (double)m.uordblks / 1e6, (double)m.hblkhd / 1e6, (double)sizeof(sim) / 1e6, (double)sizeof(terrain) / 1e6);
    eng_gpu_memory v;
    eng_gpu_memory_get(&v);
    console_print("GPU: textures %.0f MB, meshes %.0f, targets %.0f, shadows %.0f, buffers %.0f", (double)v.textures / 1e6, (double)v.meshes / 1e6, (double)v.targets / 1e6, (double)v.shadows / 1e6, (double)v.buffers / 1e6);
    if (v.budget) console_print("GPU: the driver counts %.0f MB in use and grants %.0f", (double)v.usage / 1e6, (double)v.budget / 1e6);
}
static void c_reload(int argc, const char **argv) {
    (void)argc; (void)argv;
    content *fresh = malloc(sizeof *fresh);
    if (!fresh) return;
    extern char app_data_dir[];
    if (content_load(fresh, app_data_dir)) console_print("%s", fresh->error);
    else if (fresh->item_count != g.c.item_count || fresh->piece_count != g.c.piece_count || fresh->recipe_count != g.c.recipe_count || fresh->model_count != g.c.model_count || fresh->box_count != g.c.box_count
        || fresh->research_count != g.c.research_count || fresh->node_count != g.c.node_count || fresh->creature_count != g.c.creature_count || fresh->loot_count != g.c.loot_count || fresh->material_count != g.c.material_count)
        console_print("entries were added or removed, that needs a restart");
    else { g.c = *fresh; console_print("definitions reloaded"); }
    free(fresh);
}
#define OVERLAY(fn, field, name) static void fn(int argc, const char **argv) { NUMBER(v, 1, !g.field); g.field = v > 0; console_print("%s %s", name, v > 0 ? "on" : "off"); }
OVERLAY(c_boxes, debug_boxes, "collision boxes") OVERLAY(c_nets, debug_nets, "networks") OVERLAY(c_ai, debug_ai, "creature minds") OVERLAY(c_stat, stat, "timings") OVERLAY(c_freeze, freeze, "freeze")
static void c_third(int argc, const char **argv) {
    g.third_person = argc > 1 ? atoi(argv[1]) != 0 : !g.third_person;
    g.third_angle = argc > 2 ? (float)atof(argv[2]) * PI_F / 180 : 0;
}
static void c_cull(int argc, const char **argv) { NUMBER(v, 1, 1); eng_debug_set((u32)v); console_print("engine debug bits %u: 1 no occlusion, 2 no culling", (u32)v); }

static void c_open(int argc, const char **argv) { const int w = argc > 1 ? one_of(window_ids, COUNT(window_ids), argv[1]) : 0; if (w < 0) console_print("no such window"); else app_open((window)w); }
static void c_autorun(int argc, const char **argv) { NEED_GAME NUMBER(v, 1, -1); g.run_key = v < 0 ? 3 : v > 0 ? 1 : 2; }
static void c_look(int argc, const char **argv) { NUMBER(y, 1, 0); NUMBER(p, 2, 0); g.yaw = y * PI_F / 180; g.pitch = clampf(p, -89, 89) * PI_F / 180; }
static void c_looks(int argc, const char **argv) {
    NEED_GAME
    if (argc > 1) {
        char *end;
        const unsigned long v = strtoul(argv[1], &end, 0);
        if (*end || end == argv[1] || argv[1][0] == '-' || v > 0xffffffffu) { console_print("looks [number], 0 for your own"); return; }
        me()->look = v ? look_make(look_of((u32)v)) : app_own_look();
        person_look(me());
    }
    console_print("looks %u", me()->look);
}
COMPLETE(emotes_list, EMOTE_COUNT, emote_names[i])
static void c_emote(int argc, const char **argv) {
    NEED_GAME
    const int e = argc > 1 ? one_of(emote_names, EMOTE_COUNT, argv[1]) : -1;
    if (e >= 0) { app_cmd(CMD_EMOTE, (u32)e, 0, 0); return; }
    for (int i = 0; i < EMOTE_COUNT; i++) console_print("%s", emote_names[i]);
}
/* Somebody else is here: turn to the nearest */
static void c_face(int argc, const char **argv) {
    (void)argc; (void)argv;
    if (!g.s) return;
    int best = -1;
    for (int i = 0; i < g.s->player_top; i++) if ((u32)i != g.me && player_active(g.s, (u32)i) && (best < 0 || v3_dist(g.s->players[i].body.pos, me()->body.pos) < v3_dist(g.s->players[best].body.pos, me()->body.pos))) best = i;
    if (best < 0) { console_print("nobody else is in sight"); return; }
    const vec3 d = v3_sub(g.s->players[best].body.pos, me()->body.pos);
    g.yaw = atan2f(-d.x, -d.z); g.pitch = 0;
    console_print("player %d, %.1f m away", best, (double)v3_len(d));
}
static void c_build(int argc, const char **argv) {
    const int def = argc > 1 ? content_find_piece(&g.c, argv[1]) : -1;
    g.building = def >= 0;
    g.build_def = def;
    g.build_tool = BUILD_PLACE;
}
static void c_craft(int argc, const char **argv) { const int r = argc > 1 ? content_find_recipe(&g.c, argv[1]) : -1; if (r < 0) console_print("craft.show <recipe>"); else { app_open(WIN_CRAFT); craft_select(r); } }
static void c_shot(int argc, const char **argv) {
    extern char app_shot_dir[];
    static char path[700];
    const time_t now = time(0);
    struct tm tm;
    char stamp[32] = "shot";
    if (localtime_r(&now, &tm)) strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    if (argc > 1) snprintf(path, sizeof path, "%s", argv[1]); else snprintf(path, sizeof path, "%.560s/%s.ppm", app_shot_dir, stamp);
    app_shot(path);
    console_print("saved %s", path);
}
static void c_save(int argc, const char **argv) { NEED_GAME console_print(game_save(argc > 1 ? argv[1] : g.save_name) ? "saving failed" : "saving"); }
static void c_load(int argc, const char **argv) {
    static save_info saves[64];
    const int n = saves_list(saves, 64);
    if (argc < 2) { for (int i = 0; i < n; i++) console_print("%s  day %d", saves[i].name, day_index(saves[i].time) + 1); return; }
    game_load(argv[1]);
}
static void c_new(int argc, const char **argv) {
    NUMBER(seed, 1, 1);
    int map = MAP_DRY;
    if (argc > 2) for (map = 0; map < MAP_COUNT && strcmp(argv[2], map_ids[map]); map++);
    if (map == MAP_COUNT) { console_print("maps: %s, %s", map_ids[MAP_DRY], map_ids[MAP_REGION]); return; }
    snprintf(g.save_name, sizeof g.save_name, "console"); game_new((u64)maxf(seed, 0), (world_map)map);
}
static void c_map(int argc, const char **argv) { (void)argc; (void)argv; NEED_GAME console_print("%s (%s), gen %d, world %llu", map_names[g.s->ground->map], map_ids[g.s->ground->map], g.s->ground->gen, (unsigned long long)g.s->seed); }
static void c_quit(int argc, const char **argv) { (void)argc; (void)argv; eng_quit(); }
static void c_cheats(int argc, const char **argv) { NUMBER(v, 1, 1); console_cheats(v > 0); console_print("cheats %s", v > 0 ? "on" : "off"); }

void commands_init(void) {
    #define C CVAR_CHEAT
    cmd_register("cheats", "[0|1]", "allow cheats", 0, c_cheats, 0);
    cmd_register("give", "<item> [count] [quality]", "put things in the bag", C, c_give, items_list);
    cmd_register("spawn", "<creature> [count] [raid]", "creatures in front of you", C, c_spawn, creatures_list);
    cmd_register("god", "[0|1]", "nothing hurts", C, c_god, 0);
    cmd_register("noclip", "[0|1]", "fly through everything", C, c_noclip, 0);
    cmd_register("build.free", "[0|1]", "no costs or research for building", C, c_build_free, 0);
    cmd_register("craft.free", "[0|1]", "no costs for crafting", C, c_craft_free, 0);
    cmd_register("ai.freeze", "[0|1]", "creatures stand still", C, c_no_ai, 0);
    cmd_register("weather.freeze", "[0|1]", "weather stays as it is", C, c_no_weather, 0);
    cmd_register("tp", "[place | x z [y]]", "travel, lists the places without arguments", C, c_tp, 0);
    cmd_register("cave", "[number [out side up turn pitch]]", "to a cave: metres in front of its mouth (less than 0: inside), to the side and above its floor, looking at it and turned by degrees; lists them without arguments", C, c_cave, 0);
    cmd_register("cave.air", "[0|1]", "0 leaves the ground whole over the caves, to compare frame times", C, c_cave_air, 0);
    cmd_register("time", "[hour]", "forward to an hour of the day", C, c_time, 0);
    cmd_register("weather", "[kind] [seconds]", "change the weather", C, c_weather, weather_list);
    cmd_register("season", "[name]", "forward to a season", C, c_season, season_list);
    cmd_register("research", "all | <id>", "learn things", C, c_research, research_list);
    cmd_register("insight", "<points>", "research points", C, c_insight, 0);
    cmd_register("heal", "", "full health, no afflictions", C, c_heal, 0);
    cmd_register("kill", "[me]", "every creature, or you", C, c_kill, 0);
    cmd_register("hurt", "[front|right|back|left] [points]", "a blow from that side", C, c_hurt, 0);
    cmd_register("raid", "[strength]", "start a raid", C, c_raid, 0);
    cmd_register("climate", "<0-5>", "repairs done at the climate station", C, c_climate, 0);
    cmd_register("show.model", "[model] [x y z] [degrees]", "looks at a model, clears them without arguments", 0, c_show_model, 0);
    cmd_register("crowd", "[count] [seed] [heavy | [hold] <item>...]", "dressed people ahead of you to measure with, all with the same things in the hand and on when named (hold: in the hand what one could wear), 0 removes them", C, c_crowd, 0);
    cmd_register("pool", "", "the skinned copies of characters and clothes", 0, c_pool, 0);
    cmd_register("pool.churn", "[count] [seed]", "unseen dressed parts that come and go, a third of them with every call, 0 removes them", C, c_pool_churn, 0);
    cmd_register("place", "<piece> [x y z] [degrees]", "build relative to the player", C, c_place, pieces_list);
    cmd_register("connect", "<device> <device> [power|water|items]", "link two devices", C, c_connect, 0);
    cmd_register("ui.demo", "[1|0] | people <n> | servers <n> | crowd <n> | chat | host | key | error <n> [playing] | crew [invited]", "made-up people, servers and errors, to look at the screens", C, online_demo_command, 0);
    cmd_register("looks", "[number]", "what you look like, 0 for your own", C, c_looks, 0);
    #undef C
    cmd_register("inspect", "", "what is under the crosshair", 0, c_inspect, 0);
    cmd_register("net.dump", "", "every device and its networks", 0, c_net_dump, 0);
    cmd_register("prof", "", "time of every render pass", 0, c_prof, 0);
    cmd_register("mem", "", "memory in use", 0, c_mem, 0);
    cmd_register("defs.reload", "", "read data/ again", 0, c_reload, 0);
    cmd_register("stat", "[0|1]", "timings on screen", 0, c_stat, 0);
    cmd_register("show.boxes", "[0|1]", "collision boxes", 0, c_boxes, 0);
    cmd_register("show.nets", "[0|1]", "power, water and item links", 0, c_nets, 0);
    cmd_register("show.ai", "[0|1]", "creature goals", 0, c_ai, 0);
    cmd_register("show.cull", "<bits>", "1 no occlusion culling, 2 no culling", 0, c_cull, 0);
    cmd_register("freeze", "[0|1]", "stop the simulation", 0, c_freeze, 0);
    cmd_register("thirdperson", "[0|1] [degrees]", "camera behind you or around you", 0, c_third, 0);
    cmd_register("autorun", "[0|1]", "run on by itself, as T does", 0, c_autorun, 0);
    cmd_register("look", "<yaw> [pitch]", "turn the view, degrees", 0, c_look, 0);
    cmd_register("emote", "<name>", "wave, point and so on, lists them without a name", 0, c_emote, emotes_list);
    cmd_register("face", "", "turn to the nearest other player", 0, c_face, 0);
    cmd_register("open", "<window>", "open a window", 0, c_open, window_list);
    cmd_register("build", "<piece>", "start placing a piece", 0, c_build, pieces_list);
    cmd_register("craft.show", "<recipe>", "open the crafting window on a recipe", 0, c_craft, 0);
    cmd_register("screenshot", "[file.ppm]", "save the next frame", 0, c_shot, 0);
    cmd_register("save", "[name]", "save the game", 0, c_save, 0);
    cmd_register("load", "[name]", "load a game, lists them without a name", 0, c_load, 0);
    cmd_register("new", "[seed] [dry|region]", "start a new game", 0, c_new, 0);
    cmd_register("map", "", "which map and world this is", 0, c_map, 0);
    cmd_register("quit", "", "leave the game", 0, c_quit, 0);
}
