/* The application blob inside game.pak, used in place. See assets/FORMAT.md. */
#pragma once
#include "engine.h"
#include "sim/content.h"

typedef struct pak_model { char name[40]; u32 first_part, part_count; float bounds_min[3], bounds_max[3]; i32 skeleton; u32 icon_texture; float icon_uv[4]; } pak_model;
typedef struct pak_part { u32 mesh, skin_first, vertex_count, bone; } pak_part;
typedef struct pak_skeleton { char name[40]; u32 first_bone, bone_count, first_clip, clip_count; } pak_skeleton;
typedef struct pak_bone { char name[32]; i32 parent; float pos[3], rot[4], scale; float inverse_bind[12]; } pak_bone;
/* speed: what a loop is made for, in 1/1000 m/s over the ground (walk, run ...) or rad/s (turn_*), 0 = stays on the spot.
   For a blow (swing_*, punch_*, stab ...) the millisecond at which it lands */
typedef struct pak_clip { char name[24]; float duration; u32 frame_count, first_key; u16 loop, speed; } pak_clip;
typedef struct pak_key { float pos[3], rot[4], scale; } pak_key;
typedef struct pak_font { char name[16]; u32 texture; float line_height, ascent, spread_px, atlas_px; u32 first_glyph, glyph_count; } pak_font;
typedef struct pak_glyph { u32 codepoint; float u0, v0, u1, v1, x0, y0, x1, y1, advance; } pak_glyph;

enum { FONT_UI, FONT_MONO, FONT_HEAD, FONT_COUNT };
enum { MAX_BONES_PER_RIG = 128, MAX_SKELETONS = 32 };

typedef struct assets {
    const pak_model *models; const pak_part *parts; const pak_skeleton *skeletons; const pak_bone *bones;
    const pak_clip *clips; const pak_key *keys; const pak_glyph *glyphs;
    u32 model_count, skeleton_count;
    const pak_font *fonts[FONT_COUNT];
    u16 model_of[MAX_MODELS];                 /* content model index -> pak model, NONE16 when missing */
    eng_ground ground[10];
} assets;
extern assets g_assets;

void assets_init(const content *c);           /* after eng_scene_load */
/* For eng_texture_detail: fonts, icons, noise and grass are data or read up close, they stay whole */
void assets_whole_textures(const void *extra, u64 extra_size, u8 *whole, u32 count);
int assets_model(const char *name);           /* pak model index or -1 */
int assets_carried(int model);                /* clothes nobody wears are folded or a pair: fold_X for wear_X, others as they are */
u32 assets_skinned(u16 model);                /* vertices of it that are posed for everybody who wears it */
int skeleton_bone(int skeleton, const char *name);
const pak_clip *skeleton_clip(int skeleton, const char *name); /* 0 when missing */

typedef struct bone_pose { vec3 pos; quat rot; float scale; } bone_pose;
void pose_sample(int skeleton, const pak_clip *clip, float time, bone_pose *local);
void pose_blend(bone_pose *into, const bone_pose *other, int count, float t);
/* turns: more rotation per bone in model space, children follow. 0 = none */
void pose_global(int skeleton, const bone_pose *local, const quat *turns, bone_pose *global);
/* Where a rigid part that follows a bone goes, in model space */
bone_pose pose_rigid(int skeleton, u32 bone, const bone_pose *global);
/* 3x4 row-major skinning matrices for a model's skeleton, driven by another skeleton's global pose */
void pose_matrices(int skeleton, int driver, const bone_pose *global, float *out);
