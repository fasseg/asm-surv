/* Graphics, sound and input settings. Every one is a console variable. */
#pragma once
#include "core/cvar.h"

typedef struct settings {
    float preset, scale, taa, shadow_size, shadow_distance, ao, ssr, fog, bloom, clouds, water, grass_density, grass_distance, lod, sharpen, motion_blur,
          vsync, anisotropy, mip_bias, brightness, debug, view_distance, particles, fps_cap, fov, fullscreen, textures, indoor;
    float ui_scale, hud, hints, marks, head_bob, sensitivity, invert_y;
    float master, sfx, ambient, music, interface;
    float autosave;
} settings;
extern settings set;
extern int settings_headless;     /* no window to resize */

enum { PRESET_LOW, PRESET_MEDIUM, PRESET_HIGH, PRESET_ULTRA, PRESET_CUSTOM };
void settings_init(void);
u32 settings_texture_skip(void);  /* mips left out of large textures, for eng_texture_detail */
void settings_apply(void);        /* pushes changes to the engine and mixer, call once per frame */
