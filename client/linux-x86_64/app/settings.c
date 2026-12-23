#include "app/settings.h"
#include "app/assets.h"
#include "audio/audio.h"
#include "engine.h"

settings set;
int settings_headless;
static int dirty = 1, applying;

/* What each preset sets. Medium is tuned for an integrated GPU at 1440p. */
static const struct { float *value; float v[4]; } preset_table[] = {
    { &set.scale,           { 0.5f, 0.62f, 0.8f, 1 } },
    { &set.taa,             { 1, 1, 1, 1 } },
    { &set.shadow_size,     { 1024, 1536, 2048, 4096 } },
    { &set.shadow_distance, { 60, 110, 170, 260 } },
    { &set.ao,              { 0, 1, 2, 3 } },
    { &set.ssr,             { 0, 0, 1, 2 } },
    { &set.fog,             { 0, 1, 1, 1 } },
    { &set.bloom,           { 1, 1, 1, 1 } },
    { &set.clouds,          { 0, 2, 2, 2 } },
    { &set.water,           { 0, 1, 2, 2 } },
    { &set.grass_density,   { 5, 12, 20, 28 } },
    { &set.grass_distance,  { 24, 45, 70, 100 } },
    { &set.lod,             { 0.35f, 0.6f, 1, 1.6f } },
    { &set.anisotropy,      { 0, 1, 2, 3 } },
    { &set.textures,        { 0, 1, 2, 2 } },
    { &set.indoor,          { 1, 2, 2, 2 } },
    { &set.view_distance,   { 420, 700, 1100, 1800 } },
    { &set.particles,       { 0.4f, 0.7f, 1, 1 } },
};

static void changed(void) { dirty = 1; }
u32 settings_texture_skip(void) { return 2 - (u32)clampf(set.textures, 0, 2); }
static void quality_changed(void) {
    dirty = 1;
    if (applying) return;
    const int p = (int)set.preset;
    for (size_t i = 0; p < PRESET_CUSTOM && i < COUNT(preset_table); i++)
        if (fabsf(*preset_table[i].value - preset_table[i].v[p]) > 1e-3f) { set.preset = PRESET_CUSTOM; return; }
}
static void preset_changed(void) {
    const int p = (int)set.preset;
    dirty = 1;
    if (p >= PRESET_CUSTOM) return;
    applying = 1;
    for (size_t i = 0; i < COUNT(preset_table); i++) *preset_table[i].value = preset_table[i].v[p];
    applying = 0;
}

#define S CVAR_SAVE
#define I CVAR_SAVE | CVAR_INT
#define B CVAR_SAVE | CVAR_BOOL
static const cvar vars[] = {
    { "r.preset", "0 low, 1 medium, 2 high, 3 ultra, 4 custom", &set.preset, 1, 0, 4, I, preset_changed },
    { "r.scale", "render resolution as a share of the window, the rest is upscaled", &set.scale, 0.62f, 0.35f, 1, S, quality_changed },
    { "r.taa", "temporal anti-aliasing and upscaling", &set.taa, 1, 0, 1, B, quality_changed },
    { "r.shadow_size", "shadow map size in texels", &set.shadow_size, 1536, 512, 4096, I, quality_changed },
    { "r.shadow_distance", "metres", &set.shadow_distance, 110, 20, 400, S, quality_changed },
    { "r.ao", "ambient occlusion, 0 off to 3", &set.ao, 1, 0, 3, I, quality_changed },
    { "r.ssr", "reflections on wet and metal surfaces, 0 off to 2", &set.ssr, 0, 0, 2, I, quality_changed },
    { "r.fog", "volumetric fog and light shafts", &set.fog, 1, 0, 1, B, quality_changed },
    { "r.bloom", "glow around bright things", &set.bloom, 1, 0, 1, B, quality_changed },
    { "r.clouds", "cloud quality, 0 to 2", &set.clouds, 1, 0, 2, I, quality_changed },
    { "r.water", "water reflections, 0 to 2", &set.water, 1, 0, 2, I, quality_changed },
    { "r.grass_density", "blades per square metre", &set.grass_density, 12, 0, 40, S, quality_changed },
    { "r.grass_distance", "metres", &set.grass_distance, 45, 0, 150, S, quality_changed },
    { "r.lod", "model detail, 1 = one pixel of error", &set.lod, 0.6f, 0.1f, 4, S, quality_changed },
    { "r.anisotropy", "texture filtering, 0 to 3 for 1x 4x 8x 16x", &set.anisotropy, 1, 0, 3, I, quality_changed },
    { "r.textures", "texture detail, 0 low to 2 high. A change loads them again, which takes a moment", &set.textures, 1, 0, 2, I, quality_changed },
    { "r.indoor", "light indoors: 0 as outdoors, 1 what gets in through openings and from lamps, 2 with the sun's patches", &set.indoor, 2, 0, 2, I, quality_changed },
    { "r.view_distance", "how far trees and ruins are drawn, metres", &set.view_distance, 700, 100, 3000, S, quality_changed },
    { "r.particles", "share of particles", &set.particles, 0.7f, 0, 1, S, quality_changed },
    { "r.sharpen", "sharpening after upscaling", &set.sharpen, 0.45f, 0, 1, S, changed },
    { "r.motion_blur", "smears what moves fast", &set.motion_blur, 0, 0, 1, S, changed },
    { "r.mip_bias", "negative is sharper", &set.mip_bias, 0, -2, 3, S, changed },
    { "r.brightness", "of the whole picture", &set.brightness, 1, 0.5f, 2, S, changed },
    { "r.vsync", "no torn pictures, and never more of them than the screen shows", &set.vsync, 1, 0, 1, B, changed },
    { "r.fps_cap", "pictures a second at most, 0 = no limit. Fewer keep the computer cooler", &set.fps_cap, 0, 0, 500, I, changed },
    { "r.fov", "vertical field of view in degrees", &set.fov, 62, 45, 100, S, changed },
    { "r.fullscreen", "the whole screen instead of a window", &set.fullscreen, 0, 0, 1, B, changed },
    { "r.debug", "1 occlusion 2 normals 3 motion 4 roughness 5 sky 6 depth 7 surroundings 8 indoor light", &set.debug, 0, 0, 8, CVAR_INT, changed },
    { "ui.scale", "size of texts, windows and the HUD", &set.ui_scale, 1, 0.6f, 1.6f, S, changed },
    { "ui.hud", "health, hotbar, compass, notes and everything else on the picture", &set.hud, 1, 0, 1, B, changed },
    { "ui.hints", "the next step for newcomers, at the right edge", &set.hints, 1, 0, 1, B, changed },
    { "ui.marks", "dots over what can be picked up", &set.marks, 1, 0, 1, B, changed },
    { "ui.head_bob", "how much the view sways with each step", &set.head_bob, 1, 0, 1, S, changed },
    { "in.sensitivity", "mouse speed", &set.sensitivity, 1, 0.1f, 5, S, changed },
    { "in.invert_y", "mouse forward looks down", &set.invert_y, 0, 0, 1, B, changed },
    { "snd.master", "everything together", &set.master, 0.8f, 0, 1, S, changed },
    { "snd.sfx", "steps, blows, shots, animals, machines", &set.sfx, 1, 0, 1, S, changed },
    { "snd.ambient", "wind, rain, birds and insects", &set.ambient, 0.8f, 0, 1, S, changed },
    { "snd.music", "music", &set.music, 0.5f, 0, 1, S, changed },
    { "snd.ui", "clicks, notes and signals", &set.interface, 0.7f, 0, 1, S, changed },
    { "game.autosave", "minutes between autosaves, 0 = off", &set.autosave, 5, 0, 60, S, changed },
};
#undef S
#undef I
#undef B

void settings_init(void) {
    applying = 1;
    cvar_register(vars, COUNT(vars));
    for (size_t i = 0; i < COUNT(vars); i++) *vars[i].value = vars[i].fallback;
    preset_changed();
    applying = 0;
}

void settings_apply(void) {
    if (!dirty) return;
    dirty = 0;
    const eng_gfx g = {
        .render_scale = set.scale, .taa = set.taa > 0, .shadow_size = (u32)set.shadow_size, .shadow_distance = set.shadow_distance,
        .ao = (u32)set.ao, .ssr = (u32)set.ssr, .fog = (u32)set.fog, .bloom = (u32)set.bloom, .clouds = (u32)set.clouds, .water = (u32)set.water,
        .grass_density = set.grass_density, .grass_distance = set.grass_distance, .lod_scale = set.lod, .sharpen = set.sharpen,
        .motion_blur = set.motion_blur, .vsync = set.vsync > 0, .anisotropy = (u32)set.anisotropy,
        .mip_bias = set.mip_bias + (set.taa > 0 ? log2f(set.scale) - 0.3f : 0), .brightness = set.brightness, .debug_view = (u32)set.debug,
        .indoor = (u32)set.indoor,
    };
    eng_gfx_set(&g);
    eng_texture_detail(settings_texture_skip(), assets_whole_textures);   /* nothing happens while it stays the same */
    static float full = 0;
    if (full != set.fullscreen && !settings_headless) { eng_fullscreen(set.fullscreen > 0); full = set.fullscreen; }
    audio_master(set.master);
    audio_volume(BUS_SFX, set.sfx);
    audio_volume(BUS_AMBIENT, set.ambient);
    audio_volume(BUS_MUSIC, set.music);
    audio_volume(BUS_UI, set.interface);
}
