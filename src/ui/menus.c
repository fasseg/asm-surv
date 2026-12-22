#include "ui/screens.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static char seed_text[24], name_text[32]; static int seed_focus, name_focus; static float scroll, help_scroll; static int settings_tab;
static save_info saves[64]; static int save_count = -1;

static void go(window w) { g.win_back = g.win; g.win = w; save_count = -1; scroll = 0; }

static void background(void) {
    ui_gradient((rect){ 0, 0, ui.w, ui.h * 0.5f }, RGBA(8, 10, 12, 150), RGBA(8, 10, 12, 40), 0);
    ui_gradient((rect){ 0, ui.h * 0.5f, ui.w, ui.h * 0.5f }, RGBA(8, 10, 12, 40), RGBA(8, 10, 12, 200), 0);
}

void title_draw(void) {
    background();
    if (g.win) { submenu_draw(); return; }
    const float x = 120, y = ui.h * 0.24f;
    ui_text(x, y, 110, C_TEXT, LEFT, "ASM SURV");
    ui_box((rect){ x + 4, y + 132, 420, 3 }, C_ACCENT, 1);
    ui_text(x + 4, y + 146, 22, C_DIM, LEFT, "After the climate gave up on us");
    if (save_count < 0) save_count = saves_list(saves, 64);
    float by = y + 230;
    if (save_count > 0) { if (ui_button((rect){ x, by, 300, 46 }, "Continue", 1)) game_load(saves[0].name); by += 56; }
    if (ui_button((rect){ x, by, 300, 46 }, "New game", 1)) go(WIN_NEW);
    if (ui_button((rect){ x, by += 56, 300, 46 }, "Load", save_count > 0)) go(WIN_LOAD);
    if (ui_button((rect){ x, by += 56, 300, 46 }, "Settings", 1)) go(WIN_SETTINGS);
    if (ui_button((rect){ x, by += 56, 300, 46 }, "Controls", 1)) go(WIN_HELP);
    if (ui_button((rect){ x, by += 56, 300, 46 }, "Quit", 1)) eng_quit();
}

void loading_draw(float progress, const char *what) {
    background();
    ui_text(ui.w * 0.5f, ui.h * 0.44f, 34, C_TEXT, CENTER, what);
    ui_bar((rect){ ui.w * 0.5f - 200, ui.h * 0.44f + 62, 400, 8 }, progress, C_ACCENT);
}

void pause_draw(void) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(6, 8, 9, 130), 0);
    const rect r = { ui.w * 0.5f - 190, ui.h * 0.5f - 250, 380, 480 };
    ui_panel(r);
    ui_text(ui.w * 0.5f, r.y + 22, 34, C_TEXT, CENTER, "Paused");
    float y = r.y + 84;
    const float x = r.x + 40, w = r.w - 80;
    if (ui_button((rect){ x, y, w, 44 }, "Resume", 1)) app_open(WIN_NONE);
    if (ui_button((rect){ x, y += 54, w, 44 }, "Save", !g.s->player.life.dead)) { hud_note(game_save(g.save_name) ? C_BAD : C_GOOD, "Saving"); app_open(WIN_NONE); }
    if (ui_button((rect){ x, y += 54, w, 44 }, "Load", 1)) go(WIN_LOAD);
    if (ui_button((rect){ x, y += 54, w, 44 }, "Settings", 1)) go(WIN_SETTINGS);
    if (ui_button((rect){ x, y += 54, w, 44 }, "Controls", 1)) go(WIN_HELP);
    if (ui_button((rect){ x, y += 54, w, 44 }, "Save and leave", 1)) { if (!g.s->player.life.dead) game_save(g.save_name); game_leave(); }
    ui_modal(0);
}

/* --- settings --- */
typedef struct row { const char *var, *label; const char *const *choices; int choice_count; const char *unit; } row;
static const char *const quality3[] = { "Off", "Low", "High" }, *const quality4[] = { "Off", "Low", "Medium", "High" }, *const presets[] = { "Low", "Medium", "High", "Ultra", "Custom" },
    *const aniso[] = { "1x", "4x", "8x", "16x" }, *const onoff[] = { "Off", "On" };
#define CH(a) a, COUNT(a)
static const row graphics_rows[] = {
    { "r.preset", "Preset", CH(presets) }, { "r.scale", "Render scale", 0, 0, "%" }, { "r.taa", "Temporal anti-aliasing", CH(onoff) }, { "r.sharpen", "Sharpening", 0, 0, "%" },
    { "r.shadow_size", "Shadow resolution" }, { "r.shadow_distance", "Shadow distance", 0, 0, " m" }, { "r.ao", "Ambient occlusion", CH(quality4) }, { "r.ssr", "Screen reflections", CH(quality3) },
    { "r.fog", "Volumetric fog", CH(onoff) }, { "r.bloom", "Bloom", CH(onoff) }, { "r.clouds", "Clouds", CH(quality3) }, { "r.water", "Water", CH(quality3) },
    { "r.grass_density", "Grass density" }, { "r.grass_distance", "Grass distance", 0, 0, " m" }, { "r.view_distance", "View distance", 0, 0, " m" }, { "r.lod", "Model detail" },
    { "r.anisotropy", "Texture filtering", CH(aniso) }, { "r.particles", "Particles", 0, 0, "%" }, { "r.motion_blur", "Motion blur", 0, 0, "%" } };
static const row display_rows[] = { { "r.fullscreen", "Fullscreen", CH(onoff) }, { "r.vsync", "Vertical sync", CH(onoff) }, { "r.fps_cap", "Frame rate limit, 0 = none" }, { "r.fov", "Field of view", 0, 0, "\u00b0" },
    { "r.brightness", "Brightness", 0, 0, "%" }, { "ui.scale", "Interface size", 0, 0, "%" }, { "ui.hud", "Show the HUD", CH(onoff) }, { "ui.hints", "Tutorial hints", CH(onoff) }, { "ui.head_bob", "Head bobbing", 0, 0, "%" } };
static const row sound_rows[] = { { "snd.master", "Master", 0, 0, "%" }, { "snd.sfx", "Effects", 0, 0, "%" }, { "snd.ambient", "Surroundings", 0, 0, "%" }, { "snd.music", "Music", 0, 0, "%" }, { "snd.ui", "Interface", 0, 0, "%" } };
static const row play_rows[] = { { "in.sensitivity", "Mouse speed" }, { "in.invert_y", "Invert the mouse", CH(onoff) }, { "game.autosave", "Autosave every", 0, 0, " min" } };

static void settings_rows(rect r, const row *rows, int n) {
    float y = ui_scroll(r, &scroll, (float)n * 40);
    for (int i = 0; i < n; i++, y += 40) {
        const cvar *v = cvar_find(rows[i].var);
        if (!v) continue;
        ui_text(r.x + 6, y + 8, 18, C_TEXT, LEFT, rows[i].label);
        const float x = r.x + r.w * 0.45f, w = r.w * 0.55f - 20;
        if (rows[i].choices) {
            const float bw = w / (float)rows[i].choice_count;
            for (int k = 0; k < rows[i].choice_count; k++) {
                const rect b = { x + (float)k * bw, y + 4, bw - 4, 32 };
                if ((int)*v->value == k) { ui_box(b, RGBA(92, 66, 38, 240), 4); ui_border(b, C_ACCENT, 4, 1); ui_text(b.x + b.w * 0.5f, b.y + 6, 16, C_TEXT, CENTER, rows[i].choices[k]); }
                else if (ui_button(b, rows[i].choices[k], 1)) cvar_set(v->name, (float)k);
            }
        } else {
            static const char *held; static float pending;     /* applied on release, resizing targets every frame would crawl */
            float now = held == v->name ? pending : *v->value;
            const int slow = !strcmp(v->name, "r.scale") || !strcmp(v->name, "r.shadow_size") || !strcmp(v->name, "ui.scale");
            if (ui_slider((rect){ x, y + 4, w - 90, 32 }, &now, v->lo, v->hi)) { if (v->flags & CVAR_INT) now = roundf(now); if (slow) { held = v->name; pending = now; } else cvar_set(v->name, now); }
            if (held == v->name && !(ui.down & 1)) { cvar_set(v->name, pending); held = 0; }
            const char *u = rows[i].unit ? rows[i].unit : "";
            const int percent = u[0] == '%';
            ui_textf(x + w, y + 8, 16, C_DIM, RIGHT, percent || v->flags & CVAR_INT || v->hi > 30 ? "%.0f%s" : "%.2f%s", (double)(percent ? now * 100 : now), u);
        }
    }
    ui_scroll_end();
}

static const char *const help_lines[][2] = {
    { "W A S D", "move" }, { "Shift", "run" }, { "Ctrl", "crouch" }, { "Space", "jump, swim up" }, { "Mouse left", "hit, shoot, draw a bow" }, { "Mouse right", "aim" }, { "R", "reload" },
    { "E", "take, open, use" }, { "F", "eat or use the held item" }, { "1 to 8, wheel", "hotbar" }, { "Tab", "inventory" }, { "C", "crafting" }, { "B", "building" }, { "N", "research" }, { "M", "map" },
    { "Q", "in build mode: next tool" }, { "V", "third person" }, { "G", "drop what you hold" }, { "F5", "quick save" }, { "F9", "load the last save" }, { "F11", "fullscreen" }, { "F12", "screenshot" }, { "^ or `, left of 1", "console" }, { "Esc", "close, pause" } };

void submenu_draw(void) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(6, 8, 9, 130), 0);
    const rect r = { ui.w * 0.5f - 480, ui.h * 0.5f - 380, 960, 760 };
    ui_panel(r);
    const float x = r.x + 32, w = r.w - 64;
    if (g.win == WIN_SETTINGS) {
        static const char *const tabs[] = { "Graphics", "Display", "Sound", "Game" };
        for (int i = 0; i < 4; i++) if (ui_tab((rect){ x + (float)i * 150, r.y + 18, 146, 38 }, tabs[i], settings_tab == i)) { settings_tab = i; scroll = 0; }
        const rect view = { x, r.y + 76, w, r.h - 160 };
        if (settings_tab == 0) settings_rows(view, graphics_rows, COUNT(graphics_rows));
        if (settings_tab == 1) settings_rows(view, display_rows, COUNT(display_rows));
        if (settings_tab == 2) settings_rows(view, sound_rows, COUNT(sound_rows));
        if (settings_tab == 3) settings_rows(view, play_rows, COUNT(play_rows));
    } else if (g.win == WIN_LOAD) {
        ui_text(x, r.y + 20, 30, C_TEXT, LEFT, "Load a game");
        if (save_count < 0) save_count = saves_list(saves, 64);
        const rect view = { x, r.y + 76, w, r.h - 160 };
        float y = ui_scroll(view, &scroll, (float)save_count * 62);
        for (int i = 0; i < save_count; i++, y += 62) {
            const rect q = { x, y, w - 14, 56 };
            const int h = ui_hover(q);
            ui_box(q, h ? C_HOVER : C_SLOT, 4);
            ui_text(x + 14, y + 8, 19, C_TEXT, LEFT, saves[i].name);
            char when[32] = "";
            const time_t t = (time_t)saves[i].written;
            struct tm tm;
            if (localtime_r(&t, &tm)) strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm);
            ui_textf(x + 14, y + 32, 14, C_DIM, LEFT, "Day %d, seed %llu", day_index(saves[i].time) + 1, (unsigned long long)saves[i].seed);
            ui_text(x + w - 30, y + 18, 16, C_DIM, RIGHT, when);
            if (h && ui.pressed & 1) { ui_beep(1); game_load(saves[i].name); }
        }
        ui_scroll_end();
        if (!save_count) ui_text(x, r.y + 90, 18, C_DIM, LEFT, "No saves yet");
    } else if (g.win == WIN_NEW) {
        ui_text(x, r.y + 20, 30, C_TEXT, LEFT, "New game");
        ui_text(x, r.y + 96, 18, C_TEXT, LEFT, "Name");
        ui_field((rect){ x + 140, r.y + 90, 380, 38 }, name_text, sizeof name_text, &name_focus, "my shelter");
        ui_text(x, r.y + 148, 18, C_TEXT, LEFT, "World seed");
        ui_field((rect){ x + 140, r.y + 142, 380, 38 }, seed_text, sizeof seed_text, &seed_focus, "random");
        ui_wrap(x, r.y + 210, w, 17, C_DIM, "Sixteen square kilometres of coast, desert, dead forest, highland and marsh, different for every seed. Somewhere in it stands a climate station that could still be repaired.");
        if (ui_button((rect){ x, r.y + 330, 240, 48 }, "Begin", 1)) {
            u64 seed = 0;
            if (!seed_text[0]) seed = eng_time_ns() / 1000 % 1000000007ull;
            else { char *end; seed = strtoull(seed_text, &end, 10); if (*end) seed = hash_str(seed_text); }
            snprintf(g.save_name, sizeof g.save_name, "%s", name_text[0] ? name_text : "my shelter");
            for (char *p = g.save_name; *p; p++) if (*p == '/' || *p == '.' || (u8)*p < 32) *p = '_';
            game_new(seed);
        }
    } else if (g.win == WIN_HELP) {
        ui_text(x, r.y + 20, 30, C_TEXT, LEFT, "Controls");
        const rect view = { x, r.y + 76, w, r.h - 160 };
        float y = ui_scroll(view, &help_scroll, COUNT(help_lines) * 27.0f);
        for (size_t i = 0; i < COUNT(help_lines); i++, y += 27) { ui_text(x + 220, y, 17, C_ACCENT, RIGHT, help_lines[i][0]); ui_text(x + 250, y, 17, C_TEXT, LEFT, help_lines[i][1]); }
        ui_scroll_end();
    }
    if (ui_button((rect){ r.x + r.w - 192, r.y + r.h - 62, 160, 42 }, "Back", 1)) g.win = g.mode == MODE_TITLE ? WIN_NONE : WIN_PAUSE;
    ui_modal(0);
}

void dead_draw(sim *s) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(30, 4, 2, 150), 0);
    ui_text(ui.w * 0.5f, ui.h * 0.34f, 64, C_TEXT, CENTER, "You died");
    ui_textf(ui.w * 0.5f, ui.h * 0.34f + 84, 20, C_DIM, CENTER, "Day %d. Your things stay where you fell.", day_index(s->time) + 1);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.55f, 280, 50 }, s->player.bed_piece != NONE32 ? "Wake up in bed" : "Start over at the shore", 1)) app_cmd(CMD_RESPAWN, 0, 0, 0);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.55f + 62, 280, 50 }, "Leave", 1)) game_leave();
    ui_modal(0);
}

void won_draw(sim *s) {
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(4, 14, 18, 190), 0);
    ui_text(ui.w * 0.5f, ui.h * 0.26f, 56, C_COLD, CENTER, "The station is running");
    const float w = 760;
    ui_wrap(ui.w * 0.5f - w / 2, ui.h * 0.26f + 90, w, 20, C_TEXT, "Fans the size of houses turn for the first time in forty years. It won't fix the world in your lifetime. But the next storm is a little weaker than the last one, and the one after that weaker still.");
    ui_textf(ui.w * 0.5f, ui.h * 0.26f + 220, 20, C_DIM, CENTER, "%d days, %u things made, %u pieces built, %u kills, %u deaths", day_index(s->time) + 1, s->stats.crafted, s->stats.built, s->stats.kills, s->stats.deaths);
    if (ui_button((rect){ ui.w * 0.5f - 140, ui.h * 0.66f, 280, 50 }, "Keep going", 1)) g.won = 0;
    ui_modal(0);
}
