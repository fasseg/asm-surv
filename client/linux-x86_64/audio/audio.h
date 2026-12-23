/* 3D sound through PipeWire. All calls are main thread only and never block. */
#pragma once
#include "core/base.h"

typedef enum audio_bus { BUS_SFX, BUS_AMBIENT, BUS_MUSIC, BUS_UI, BUS_COUNT } audio_bus;

int audio_init(const char *sound_dir);     /* 0 ok. -1 = no server: everything else becomes a no-op */
void audio_shutdown(void);
int audio_sound(const char *name);         /* id by name, with or without "_loop". -1 unknown. From sound_dir/<name>[_1.._n].wav|ogg, else synthesised */
u32 audio_play(int sound, audio_bus bus, float volume, float pitch);                /* 2D. Returns a voice handle, 0 if none */
u32 audio_play_at(int sound, audio_bus bus, vec3 pos, float volume, float pitch, float range);
u32 audio_play_dry(int sound, vec3 pos, float volume, float pitch, float range);    /* on BUS_SFX, and nothing in the open throws it back. Rooms do */
u32 audio_loop(int sound, audio_bus bus, float volume, float pitch);
void audio_voice_set(u32 voice, vec3 pos, float volume, float pitch);               /* stale handles are ignored */
void audio_stop(u32 voice, float fade_seconds);
int audio_playing(u32 voice);              /* 0 once it has ended or was never started */
void audio_listener(vec3 pos, float yaw);
void audio_volume(audio_bus bus, float volume);
void audio_master(float volume);
void audio_muffle(float amount);           /* 0 open air .. 1 indoors: low-passes BUS_AMBIENT and turns the echo of BUS_SFX into that of a room */
/* Renders without a server, for tests. Interleaved stereo at 48 kHz. */
void audio_render(float *out, int frames);
int audio_init_offline(const char *sound_dir);
