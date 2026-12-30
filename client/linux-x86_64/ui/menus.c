#include "app/lobby.h"
#include "app/online.h"
#include "ui/online.h"
#include "ui/screens.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static world_map new_map = MAP_DRY;
static char seed_text[24], name_text[32]; static int seed_focus, name_focus; static float scroll, help_scroll; static int settings_tab;
static save_info saves[64]; static int save_count = -1;

static int cursor = -1;                              /* line picked with the arrow keys */
static void go(window w) { g.win_back = g.win; g.win = w; save_count = -1; scroll = 0; cursor = -1; }

enum { COLUMN_X = 116, COLUMN_W = 380, LINE_H = 56 };

/* Dark on the left for the text, a little at the top and bottom, the picture stays free */
static void scrim(float strength) {
    ui_across((rect){ 0, 0, 900, ui.h }, RGBA(5, 7, 9, (int)(225 * strength)), RGBA(5, 7, 9, 0));
    ui_gradient((rect){ 0, 0, ui.w, 190 }, RGBA(5, 7, 9, (int)(120 * strength)), RGBA(5, 7, 9, 0), 0);
    ui_gradient((rect){ 0, ui.h - 240, ui.w, 240 }, RGBA(5, 7, 9, 0), RGBA(5, 7, 9, (int)(190 * strength)), 0);
}

/* Ash drifting past the lens */
static void ash(void) {
    for (u32 i = 0; i < 46; i++) {
        const float a = (float)(hash_u32(i * 7 + 1) & 0xffff) / 65535, b = (float)(hash_u32(i * 7 + 2) & 0xffff) / 65535, c = (float)(hash_u32(i * 7 + 3) & 0xffff) / 65535;
        const float x = fmodf(a * ui.w + g.time * (14 + 34 * c) + sinf(g.time * (0.3f + b) + a * 40) * 26, ui.w + 20) - 10;
        const float y = fmodf(b * ui.h + g.time * (5 + 13 * a), ui.h + 20) - 10, size = 1.6f + 3.2f * c * c;
        ui_box((rect){ x, y, size, size }, RGBA(255, 214, 160, (int)(26 + 70 * c * (0.6f + 0.4f * sinf(g.time * 1.7f + a * 60)))), size);
    }
}

void menu_back_drop(float strength) { scrim(strength); ash(); }

/* One line of a menu column. Reacts to the mouse and to the arrow keys. */
static float line_h = LINE_H;                        /* less when the column would run off the screen */
static void column_fit(float y, int lines, float extra) { line_h = clampf((ui.h - 24 - y - extra) / (float)lines, 30, LINE_H); }
static int menu_line(float x, float *y, int index, const char *label, int enabled) {
    const int hit = ui_item((rect){ x, *y, COLUMN_W, line_h - 6 }, label, enabled, cursor == index) || (enabled && cursor == index && ui_key(28));
    *y += line_h;
    return hit;
}
static void menu_keys(int count) {
    if (g.console) return;
    if (ui_key_typed(108)) { cursor = (cursor + 1) % count; ui_beep(0); }
    if (ui_key_typed(103)) { cursor = (cursor + count - 1 + (cursor < 0)) % count; ui_beep(0); }
    static float x, y;
    if (fabsf(ui.mx - x) + fabsf(ui.my - y) > 2) { x = ui.mx; y = ui.my; cursor = -1; }
}

static void ago(char *out, size_t size, i64 then) {
    const double s = difftime(time(0), (time_t)then);
    if (s < 90) snprintf(out, size, "just now");
    else if (s < 5400) snprintf(out, size, "%.0f minutes ago", s / 60);
    else if (s < 129600) snprintf(out, size, "%.0f hours ago", s / 3600);
    else snprintf(out, size, "%.0f days ago", s / 86400);
}

/* A shared world isn't played alone: it goes to the page for hosting */
static void load_or_host(const char *name) { if (online_save_is(name)) online_host_save(name); else game_load(name); }

void title_draw(void) {
    static float shown;
    shown = minf(shown + ui.dt, 10);
    scrim(1);
    ash();
    const int covered = g.win == WIN_ONLINE && ui.w < 1860;     /* the wide sheet lies over the column */
    if (covered) { submenu_draw(); return; }
    const float x = COLUMN_X, top = ui.h > 900 ? ui.h * 0.15f : ui.h * 0.06f, in = smoothf(0.3f, 1.8f, shown);
    ui_head(x - 6, top, 172, 0.02f + 0.05f * (1 - in), fade(RGBA(240, 232, 214, 255), in), LEFT, "ASM SURV");
    ui_across((rect){ x, top + 206, 470 * in, 2 }, C_ACCENT, fade(C_ACCENT, 0));
    ui_head(x, top + 220, 27, 0.16f, fade(RGBA(214, 190, 156, 255), 0.9f * smoothf(1, 2.4f, shown)), LEFT, "AFTER THE CLIMATE GAVE UP ON US");
    if (save_count < 0) save_count = saves_list(saves, 64);
    float y = top + 318;
    int n = 0;
    if (!g.win) menu_keys(save_count > 0 ? 7 : 6);
    column_fit(y, save_count > 0 ? 7 : 6, save_count > 0 ? 26 : 0);
    if (save_count > 0) {
        char when[32];
        ago(when, sizeof when, saves[0].written);
        if (menu_line(x, &y, n++, "CONTINUE", 1)) load_or_host(saves[0].name);
        ui_textf(x + 2, y - 8, 16, fade(C_DIM, 0.95f), LEFT, "%s, day %d, %s", saves[0].name, day_index(saves[0].time) + 1, when);
        y += 26;
    }
    if (menu_line(x, &y, n++, "NEW GAME", 1)) go(WIN_NEW);
    if (menu_line(x, &y, n++, "LOAD", save_count > 0)) go(WIN_LOAD);
    if (menu_line(x, &y, n++, "MULTIPLAYER", 1)) { go(WIN_ONLINE); online_open(); }
    if (menu_line(x, &y, n++, "SETTINGS", 1)) go(WIN_SETTINGS);
    if (menu_line(x, &y, n++, "CONTROLS", 1)) go(WIN_HELP);
    if (menu_line(x, &y, n++, "QUIT", 1)) eng_quit();
    if (g.win) submenu_draw();
    if (shown < 1.6f) ui_box((rect){ 0, 0, ui.w, ui.h }, fade(RGBA(0, 0, 0, 255), 1 - smoothf(0.1f, 1.6f, shown)), 0);
}

void loading_draw(float progress, const char *what) {
    static const char *const tips[] = {
        "Wet clothes pull the warmth out of you. Find a roof before the rain does.",
        "Materials change what you make. A hard metal edge lasts, a soft one bends.",
        "Smoke and noise carry far. A big base draws raiders, a torch gives you away at night.",
        "Dismantling finds teaches you things no workbench will.",
        "Every wall rests on something. Take away the wrong one and the roof follows.",
        "Dust storms ruin lungs and machines. Seal the room, run the filter.",
        "Solar panels sleep at night. Batteries don't have to." };
    static int tip = -1;
    if (tip < 0 || progress < 0.02f) tip = (int)(eng_time_ns() / 1000000 % COUNT(tips));
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 150), 0);
    scrim(1);
    ash();
    const float x = COLUMN_X, y = ui.h - 220;
    ui_head(x, y, 54, 0.04f, C_TEXT, LEFT, what);
    ui_text(x, y + 74, 21, RGBA(206, 198, 180, 255), LEFT, tips[tip]);
    ui_box((rect){ x, y + 122, ui.w - 2 * x, 2 }, RGBA(255, 255, 255, 34), 0);
    ui_box((rect){ x, y + 121, (ui.w - 2 * x) * progress, 4 }, C_ACCENT, 0);
}

/* The world goes on for the others, so nothing here is called a pause */
static void online_pause_draw(void) {
    const float x = COLUMN_X, top = ui.h * (ui.h > 900 ? 0.2f : 0.08f);
    const int hosting = online_now.hosting;
    int others = 0;
    for (u32 i = 0; i < MAX_PLAYERS; i++) others += online_now.people[i].here && i != g.me;
    float y = top + 72, right = 760;
    char text[200];
    ui_head(x - 1, top, 62, 0.03f, C_TEXT, LEFT, "THE WORLD GOES ON");
    y = top + 92;
    ui_across((rect){ x, y, 380, 2 }, C_ACCENT, fade(C_ACCENT, 0));
    y += 12;
    ui_fit(x, y, right - x, 19, RGBA(206, 190, 162, 255), online_server_name());
    if (others) snprintf(text, sizeof text, "Day %d, you and %d other%s", day_index(g.s->time) + 1, others, others > 1 ? "s" : ""); else snprintf(text, sizeof text, "Day %d, nobody else is here", day_index(g.s->time) + 1);
    ui_text(x, y + 26, 16, C_DIM, LEFT, text);
    if (g.s->rules.pvp || g.s->rules.raze) { ui_text(x, y + 48, 16, C_ACCENT, LEFT, g.s->rules.pvp && g.s->rules.raze ? "Players can hurt each other and damage buildings" : g.s->rules.pvp ? "Players can hurt each other" : "Players can damage each other's buildings"); y += 22; }
    y += 72;
    const int lines = hosting ? 6 : 5;
    int n = 0;
    column_fit(y, lines, 60);
    menu_keys(lines);
    if (menu_line(x, &y, n++, "RESUME", 1)) app_open(WIN_NONE);
    if (hosting && menu_line(x, &y, n++, "SAVE", 1)) { hud_note(game_save(g.save_name) ? C_BAD : C_GOOD, "Saving"); app_open(WIN_NONE); }
    if (menu_line(x, &y, n++, "PLAYERS", 1)) go(WIN_PLAYERS);
    if (menu_line(x, &y, n++, "SETTINGS", 1)) go(WIN_SETTINGS);
    if (menu_line(x, &y, n++, "CONTROLS", 1)) go(WIN_HELP);
    if (menu_line(x, &y, n++, hosting ? "SAVE AND CLOSE" : "LEAVE", 1)) { if (hosting) game_save(g.save_name); game_leave(); return; }
    text[0] = 0;
    if (hosting) snprintf(text, sizeof text, others ? "This game runs on your computer. Closing it sends everybody out." : "This game runs on your computer and ends with you.");
    else if (online_now.stay > 0) {
        snprintf(text, sizeof text, "Your body stays in the world for another %.0f seconds and can be attacked", (double)online_now.stay);
        if (online_now.stay_fight > online_now.stay) snprintf(text + strlen(text), sizeof text - strlen(text), ", after a fight for %.0f minutes", (double)(online_now.stay_fight / 60));
        snprintf(text + strlen(text), sizeof text - strlen(text), ".");
    }
    if (text[0]) ui_wrap(x + 2, y, 440, 16, C_DIM, text);
}

void pause_draw(void) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 105), 0);
    scrim(1);
    if (online_now.on) { online_pause_draw(); ui_modal(0); return; }
    const float x = COLUMN_X, top = ui.h * 0.2f;
    line_h = LINE_H;
    ui_head(x - 3, top, 96, 0.03f, C_TEXT, LEFT, "PAUSED");
    ui_across((rect){ x, top + 118, 380, 2 }, C_ACCENT, fade(C_ACCENT, 0));
    ui_textf(x, top + 132, 19, RGBA(206, 190, 162, 255), LEFT, "%s, day %d", g.save_name, day_index(g.s->time) + 1);
    float y = top + 200;
    menu_keys(6);
    if (menu_line(x, &y, 0, "RESUME", 1)) app_open(WIN_NONE);
    if (menu_line(x, &y, 1, "SAVE", !me()->life.dead)) { hud_note(game_save(g.save_name) ? C_BAD : C_GOOD, "Saving"); app_open(WIN_NONE); }
    if (menu_line(x, &y, 2, "LOAD", 1)) go(WIN_LOAD);
    if (menu_line(x, &y, 3, "SETTINGS", 1)) go(WIN_SETTINGS);
    if (menu_line(x, &y, 4, "CONTROLS", 1)) go(WIN_HELP);
    if (menu_line(x, &y, 5, "SAVE AND LEAVE", 1)) { if (!me()->life.dead) game_save(g.save_name); game_leave(); }
    ui_modal(0);
}

/* --- settings --- */
typedef struct row { const char *var, *label; const char *const *choices; int choice_count; const char *unit, *zero; } row;      /* zero: what the lowest end is called, whole steps above it */
static const char *const quality3[] = { "Off", "Low", "High" }, *const quality4[] = { "Off", "Low", "Medium", "High" }, *const presets[] = { "Low", "Medium", "High", "Ultra", "Custom" },
    *const aniso[] = { "1x", "4x", "8x", "16x" }, *const detail3[] = { "Low", "Medium", "High" }, *const onoff[] = { "Off", "On" };
#define CH(a) a, COUNT(a)
static const row graphics_rows[] = {
    { "r.preset", "Preset", CH(presets) }, { "r.scale", "Render scale", 0, 0, "%" }, { "r.taa", "Temporal anti-aliasing", CH(onoff) }, { "r.sharpen", "Sharpening", 0, 0, "%" },
    { "r.shadow_size", "Shadow resolution" }, { "r.shadow_distance", "Shadow distance", 0, 0, " m" }, { "r.ao", "Ambient occlusion", CH(quality4) }, { "r.ssr", "Screen reflections", CH(quality3) },
    { "r.indoor", "Indoor light", CH(quality3) }, { "r.fog", "Volumetric fog", CH(onoff) }, { "r.bloom", "Bloom", CH(onoff) }, { "r.clouds", "Clouds", CH(quality3) }, { "r.water", "Water", CH(quality3) },
    { "r.grass_density", "Grass density" }, { "r.grass_distance", "Grass distance", 0, 0, " m" }, { "r.view_distance", "View distance", 0, 0, " m" }, { "r.lod", "Model detail" },
    { "r.textures", "Texture detail", CH(detail3) }, { "r.anisotropy", "Texture filtering", CH(aniso) }, { "r.particles", "Particles", 0, 0, "%" }, { "r.motion_blur", "Motion blur", 0, 0, "%" } };
static const row display_rows[] = { { "r.fullscreen", "Fullscreen", CH(onoff) }, { "r.vsync", "Vertical sync", CH(onoff) }, { "r.fps_cap", "Frame rate limit", 0, 0, " fps", "none" }, { "r.fov", "Field of view", 0, 0, "\u00b0" },
    { "r.brightness", "Brightness", 0, 0, "%" }, { "ui.scale", "Interface size", 0, 0, "%" }, { "ui.hud", "Show the HUD", CH(onoff) }, { "ui.hints", "Tutorial hints", CH(onoff) }, { "ui.marks", "Mark things to pick up", CH(onoff) }, { "ui.head_bob", "Head bobbing", 0, 0, "%" } };
static const row sound_rows[] = { { "snd.master", "Master", 0, 0, "%" }, { "snd.sfx", "Effects", 0, 0, "%" }, { "snd.ambient", "Surroundings", 0, 0, "%" }, { "snd.music", "Music", 0, 0, "%" }, { "snd.ui", "Interface", 0, 0, "%" } };
static const row play_rows[] = { { "in.sensitivity", "Mouse speed" }, { "in.invert_y", "Invert up and down", CH(onoff) }, { "game.autosave", "Autosave every", 0, 0, " min", "never" } };

enum { ROW_H = 46 };
static const char *row_help;
static void settings_rows(rect r, const row *rows, int n) {
    float y = ui_scroll(r, &scroll, (float)n * ROW_H);
    for (int i = 0; i < n; i++, y += ROW_H) {
        const cvar *v = cvar_find(rows[i].var);
        if (!v) continue;
        const rect line = { r.x, y, r.w - 12, ROW_H - 2 };
        const int over = ui.my >= r.y && ui.my < r.y + r.h && ui_hover(line);
        if (over) row_help = v->help;
        ui_box(line, over ? RGBA(255, 255, 255, 16) : i & 1 ? RGBA(255, 255, 255, 5) : 0, 0);
        ui_text(r.x + 14, y + 11, 18, over ? RGBA(255, 246, 230, 255) : C_TEXT, LEFT, rows[i].label);
        const float x = r.x + r.w * 0.45f, w = r.w * 0.55f - 28;
        if (rows[i].choices) {
            const float bw = w / (float)rows[i].choice_count;
            for (int k = 0; k < rows[i].choice_count; k++) {
                const rect b = { x + (float)k * bw, y + 6, bw - 4, 32 };
                if ((int)*v->value == k) { ui_gradient(b, RGBA(186, 108, 38, 235), RGBA(146, 80, 26, 235), 2); ui_text(b.x + b.w * 0.5f, b.y + 6, 16, RGBA(255, 248, 236, 255), CENTER, rows[i].choices[k]); }
                else if (ui_button(b, rows[i].choices[k], 1)) cvar_set(v->name, (float)k);
            }
        } else {
            static const char *held; static float pending;     /* applied on release, resizing targets every frame would crawl */
            float now = held == v->name ? pending : *v->value;
            const int slow = !strcmp(v->name, "r.scale") || !strcmp(v->name, "r.shadow_size") || !strcmp(v->name, "ui.scale");
            if (ui_slider((rect){ x + 8, y + 6, w - 104, 32 }, &now, v->lo, v->hi)) { if (v->flags & CVAR_INT || rows[i].zero) now = roundf(now); if (!strcmp(v->name, "r.fps_cap") && now < 30) now = now < 15 ? 0 : 30; if (slow) { held = v->name; pending = now; } else cvar_set(v->name, now); }
            if (held == v->name && !(ui.down & 1)) { cvar_set(v->name, pending); held = 0; }
            const char *u = rows[i].unit ? rows[i].unit : "";
            const int percent = u[0] == '%', none = now <= 0 && rows[i].zero;
            if (none) ui_text(x + w - 4, y + 12, 16, C_DIM, RIGHT, rows[i].zero);
            else ui_textf(x + w - 4, y + 12, 16, C_DIM, RIGHT, percent || v->flags & CVAR_INT || v->hi > 30 ? "%.0f%s" : "%.2f%s", (double)(percent ? now * 100 : now), u);
        }
    }
    ui_scroll_end();
}

static const char *const help_lines[][2] = {
    { "W A S D", "move" }, { "Shift", "run" }, { "T", "run on by itself. Shift walks instead; T, W, S or E ends it" }, { "Ctrl", "crouch" }, { "Space", "jump, swim up" }, { "Mouse left", "hit, shoot, draw a bow" }, { "Mouse right", "aim" }, { "R", "reload" },
    { "E", "take, open, use" }, { "F", "eat or use the held item" }, { "1 to 8, wheel", "hotbar" }, { "Tab", "inventory. With others: tap it, or hold it to see who is here" }, { "Enter", "with others: chat" }, { "Middle click", "in the inventory or a chest: split a stack" }, { "C", "crafting" }, { "B", "building" }, { "X", "wave. Hold it for more: point, cheer, sit down" }, { "N", "research" }, { "M", "map" },
    { "Q", "in build mode: next tool" }, { "R, wheel", "in build mode: turn by 90\u00b0, by 15\u00b0" }, { "V", "third person" }, { "O", "with others: your crew" }, { "L", "with others: who may open this" }, { "G", "drop what you hold" }, { "F5", "quick save" }, { "F9", "load the last save" }, { "F11", "fullscreen" }, { "F12", "screenshot" }, { "^ or `, left of 1", "console" }, { "Esc", "close, pause" } };

void submenu_draw(void) {
    ui_modal(1);
    if (g.mode != MODE_TITLE) { ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 105), 0); scrim(1); }
    /* The sheet slides in beside the column */
    const float in = ui_ease(0x5ee7u + (u32)g.win, 1, 11), left = g.mode == MODE_TITLE ? 790 : maxf(ui.w * 0.5f - 560, 60);
    const int wide = g.win == WIN_ONLINE || g.win == WIN_PLAYERS;   /* tables need room, also on a small or enlarged screen */
    const float at = wide ? maxf(minf(left, ui.w - 60 - 1030), 40) : left, high = wide && ui.h < 900 ? 0.93f : 0.8f;
    const rect r = { at + 60 * (1 - in), ui.h * (1 - high) * 0.5f, minf(ui.w - at - (wide ? 60 : 90), 1120), ui.h * high };
    ui_panel(r);
    const float x = r.x + 40, w = r.w - 80;
    row_help = 0;
    if (g.win == WIN_SETTINGS) {
        static const char *const tabs[] = { "GRAPHICS", "DISPLAY", "SOUND", "GAME" };
        for (int i = 0; i < 4; i++) if (ui_tab((rect){ x + (float)i * 150, r.y + 24, 146, 42 }, tabs[i], settings_tab == i)) { settings_tab = i; scroll = 0; }
        const rect view = { x, r.y + 92, w, r.h - 186 };
        if (settings_tab == 0) settings_rows(view, graphics_rows, COUNT(graphics_rows));
        if (settings_tab == 1) settings_rows(view, display_rows, COUNT(display_rows));
        if (settings_tab == 2) settings_rows(view, sound_rows, COUNT(sound_rows));
        if (settings_tab == 3) settings_rows(view, play_rows, COUNT(play_rows));
        if (row_help) ui_text(x, r.y + r.h - 56, 16, C_DIM, LEFT, row_help);
    } else if (g.win == WIN_LOAD) {
        ui_head(x, r.y + 24, 44, 0.03f, C_TEXT, LEFT, "LOAD A GAME");
        if (save_count < 0) save_count = saves_list(saves, 64);
        const rect view = { x, r.y + 92, w, r.h - 186 };
        float y = ui_scroll(view, &scroll, (float)save_count * 78);
        for (int i = 0; i < save_count; i++, y += 78) {
            const rect q = { x, y, w - 14, 70 };
            const int h = ui_hover(q);
            ui_box(q, RGBA(255, 255, 255, h ? 22 : 9), 2);
            if (h) ui_box((rect){ x, y, 3, 70 }, C_ACCENT, 0);
            ui_head(x + 20, y + 8, 28, 0.03f, C_TEXT, LEFT, saves[i].name);
            char when[32] = "";
            const time_t t = (time_t)saves[i].written;
            struct tm tm;
            if (localtime_r(&t, &tm)) strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
            ui_textf(x + 20, y + 44, 15, C_DIM, LEFT, "Day %d, %s, seed %llu", day_index(saves[i].time) + 1, map_names[saves[i].map], (unsigned long long)saves[i].seed);
            ui_text(x + w - 34, y + 25, 16, C_DIM, RIGHT, when);
            if (h && ui.pressed & 1) { ui_beep(1); load_or_host(saves[i].name); }
        }
        ui_scroll_end();
        if (!save_count) ui_text(x, r.y + 90, 18, C_DIM, LEFT, "No saves yet");
    } else if (g.win == WIN_NEW) {
        ui_head(x, r.y + 24, 44, 0.03f, C_TEXT, LEFT, "NEW GAME");
        ui_text(x, r.y + 116, 18, C_DIM, LEFT, "Name");
        ui_field((rect){ x + 140, r.y + 108, 420, 40 }, name_text, sizeof name_text, &name_focus, "my shelter");
        ui_text(x, r.y + 170, 18, C_DIM, LEFT, "World seed");
        ui_field((rect){ x + 140, r.y + 162, 420, 40 }, seed_text, sizeof seed_text, &seed_focus, "random");
        ui_text(x, r.y + 224, 18, C_DIM, LEFT, "Map");
        static const world_map maps[MAP_COUNT] = { MAP_DRY, MAP_REGION };
        static const char *const tabs[MAP_COUNT] = { "DRY BASIN", "FIVE LANDS" };
        static const char *const about[MAP_COUNT] = {
            [MAP_DRY] = "Sixteen square kilometres of warm savanna around a lake, closed in by cliffs and different for every seed: waterholes, dry riverbeds, mesas, dunes and a range of hills. A kind place to begin. Somewhere in it stands a climate station that could still be repaired.",
            [MAP_REGION] = "Sixteen square kilometres of coast, desert, dead forest, highland and marsh, different for every seed. Somewhere in it stands a climate station that could still be repaired.",
        };
        for (int i = 0; i < MAP_COUNT; i++) if (ui_tab((rect){ x + 140 + (float)i * 212, r.y + 216, 208, 40 }, tabs[i], new_map == maps[i])) new_map = maps[i];
        const float told = ui_wrap(x, r.y + 286, minf(w, 720), 20, RGBA(206, 198, 180, 255), about[new_map]);
        if (ui_button((rect){ x, r.y + 286 + told + 30, 260, 52 }, "Begin", 1)) {
            u64 seed = 0;
            if (!seed_text[0]) seed = eng_time_ns() / 1000 % 1000000007ull;
            else { char *end; seed = strtoull(seed_text, &end, 10); if (*end) seed = hash_str(seed_text); }
            snprintf(g.save_name, sizeof g.save_name, "%s", name_text[0] ? name_text : "my shelter");
            for (char *p = g.save_name; *p; p++) if (*p == '/' || *p == '.' || (u8)*p < 32) *p = '_';
            game_new(seed, new_map);
        }
    } else if (g.win == WIN_HELP) {
        ui_head(x, r.y + 24, 44, 0.03f, C_TEXT, LEFT, "CONTROLS");
        const rect view = { x, r.y + 92, w, r.h - 186 };
        float y = ui_scroll(view, &help_scroll, COUNT(help_lines) * 32.0f);
        for (size_t i = 0; i < COUNT(help_lines); i++, y += 32) { ui_text(x + 240, y, 19, C_ACCENT, RIGHT, help_lines[i][0]); ui_text(x + 274, y, 19, C_TEXT, LEFT, help_lines[i][1]); }
        ui_scroll_end();
    }
    if (wide) { if (g.win == WIN_ONLINE) online_page(r); else online_players_page(r); ui_modal(0); return; }   /* these have a foot and dialogs of their own */
    if (ui_button((rect){ r.x + r.w - 200, r.y + r.h - 64, 160, 42 }, "Back", 1)) g.win = g.mode == MODE_TITLE ? WIN_NONE : WIN_PAUSE;
    ui_modal(0);
}

void dead_draw(sim *s) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(30, 4, 2, 130), 0);
    const float top = ui.h * 0.3f, cx = ui.w * 0.5f;
    ui_gradient((rect){ 0, top - 110, ui.w, 130 }, RGBA(10, 3, 2, 0), RGBA(10, 3, 2, 200), 0);     /* letters read on snow and in leaves */
    ui_box((rect){ 0, top + 20, ui.w, 210 }, RGBA(10, 3, 2, 200), 0);
    ui_gradient((rect){ 0, top + 230, ui.w, 240 }, RGBA(10, 3, 2, 200), RGBA(10, 3, 2, 0), 0);
    ui_head(cx, top, 130, 0.06f, C_TEXT, CENTER, "YOU DIED");
    const char *const cause = death_cause();
    if (cause[0]) ui_text(cx, top + 150, 30, RGBA(255, 150, 120, 255), CENTER, cause);
    ui_textf(cx, top + (cause[0] ? 196 : 166), 20, C_TEXT, CENTER, grave_marks(&(vec3){ 0 }, 1) ? "Day %d. Your things stay where you fell, the map and the compass show the place." : "Day %d. You had nothing with you.", day_index(s->time) + 1);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.55f, 280, 50 }, me()->bed_piece != NONE32 ? "Wake up in bed" : "Start over at the old camp", 1)) app_cmd(CMD_RESPAWN, 0, 0, 0);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.55f + 62, 280, 50 }, "Leave", 1)) game_leave();
    ui_modal(0);
}

void won_draw(sim *s) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(4, 14, 18, 190), 0);
    ui_head(ui.w * 0.5f, ui.h * 0.22f, 92, 0.04f, C_COLD, CENTER, "THE STATION IS RUNNING");
    const float w = 760;
    ui_wrap(ui.w * 0.5f - w / 2, ui.h * 0.26f + 90, w, 20, C_TEXT, "Fans the size of houses turn for the first time in forty years. It won't fix the world in your lifetime. But the next storm is a little weaker than the last one, and the one after that weaker still.");
    ui_textf(ui.w * 0.5f, ui.h * 0.26f + 220, 20, C_DIM, CENTER, "%d days, %u things made, %u pieces built, %u kills, %u deaths", day_index(s->time) + 1, me()->stats.crafted, me()->stats.built, me()->stats.kills, me()->stats.deaths);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.66f, 280, 50 }, "Keep going", 1)) g.won = 0;
    ui_modal(0);
}
