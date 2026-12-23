#include <stdio.h>
#include "app/assets.h"

assets g_assets;
static bone_pose rest_inverse[MAX_SKELETONS][MAX_BONES_PER_RIG];
static u32 minu(u32 a, u32 b) { return a < b ? a : b; }

typedef struct pak_header { u32 magic, version, model_count, part_count, skeleton_count, clip_count, bone_count, key_count, skin_vertex_count,
    ground_count, font_count, glyph_count, models, parts, skeletons, clips, bones, keys, skin_vertices, ground, fonts, glyphs,
    noise_texture, grass_texture, grass_normal_texture, leaf_texture; } pak_header;

static const void *table(const u8 *base, u64 size, u32 offset, u32 count, size_t stride) {
    if (offset % 4 || (u64)offset + (u64)count * stride > size) die("game.pak: damaged application data");
    return base + offset;
}

u32 assets_skinned(u16 model) {
    if (model >= g_assets.model_count) return 0;
    u32 sum = 0;
    const pak_part *parts = &g_assets.parts[g_assets.models[model].first_part];
    for (u32 i = 0; i < g_assets.models[model].part_count; i++) if (parts[i].skin_first != 0xffffffffu) sum += parts[i].vertex_count;
    return sum;
}

int assets_model(const char *name) {
    for (u32 i = 0; i < g_assets.model_count; i++) if (!strncmp(g_assets.models[i].name, name, 40)) return (int)i;
    return -1;
}

int assets_carried(int model) {
    char name[44];
    if (model < 0 || (u32)model >= g_assets.model_count || strncmp(g_assets.models[model].name, "wear_", 5)) return model;
    snprintf(name, sizeof name, "fold_%.38s", g_assets.models[model].name + 5);
    const int folded = assets_model(name);
    return folded < 0 ? model : folded;
}

int skeleton_bone(int skeleton, const char *name) {
    if (skeleton < 0) return -1;
    const pak_skeleton *s = &g_assets.skeletons[skeleton];
    for (u32 i = 0; i < s->bone_count; i++) if (!strncmp(g_assets.bones[s->first_bone + i].name, name, 32)) return (int)i;
    return -1;
}

const pak_clip *skeleton_clip(int skeleton, const char *name) {
    if (skeleton < 0) return 0;
    const pak_skeleton *s = &g_assets.skeletons[skeleton];
    for (u32 i = 0; i < s->clip_count; i++) if (!strncmp(g_assets.clips[s->first_clip + i].name, name, 24)) return &g_assets.clips[s->first_clip + i];
    return 0;
}

void assets_whole_textures(const void *extra, u64 extra_size, u8 *whole, u32 count) {
    const u8 *base = extra;
    const pak_header *h = extra;
    if (!base || extra_size < sizeof *h || h->magic != 0x56525553u || h->version != 1) return;   /* assets_init says what is wrong */
    const u32 named[] = { h->noise_texture, h->grass_texture, h->grass_normal_texture };
    for (size_t i = 0; i < COUNT(named); i++) if (named[i] < count) whole[named[i]] = 1;
    if (h->fonts % 4 == 0 && (u64)h->fonts + (u64)h->font_count * sizeof(pak_font) <= extra_size) {
        const pak_font *f = (const pak_font *)(base + h->fonts);
        for (u32 i = 0; i < h->font_count; i++) if (f[i].texture < count) whole[f[i].texture] = 1;
    }
    if (h->models % 4 == 0 && (u64)h->models + (u64)h->model_count * sizeof(pak_model) <= extra_size) {
        const pak_model *m = (const pak_model *)(base + h->models);
        for (u32 i = 0; i < h->model_count; i++) if (m[i].icon_texture < count) whole[m[i].icon_texture] = 1;
    }
}

void assets_init(const content *c) {
    u64 size;
    const u8 *base = eng_pak_extra(&size);
    const pak_header *h = (const pak_header *)base;
    if (!base || size < sizeof *h || h->magic != 0x56525553u || h->version != 1) die("game.pak has no usable application data, run `make assets`");
    assets *a = &g_assets;
    a->model_count = h->model_count;
    a->skeleton_count = h->skeleton_count;
    a->models = table(base, size, h->models, h->model_count, sizeof(pak_model));
    a->parts = table(base, size, h->parts, h->part_count, sizeof(pak_part));
    a->skeletons = table(base, size, h->skeletons, h->skeleton_count, sizeof(pak_skeleton));
    a->clips = table(base, size, h->clips, h->clip_count, sizeof(pak_clip));
    a->bones = table(base, size, h->bones, h->bone_count, sizeof(pak_bone));
    a->keys = table(base, size, h->keys, h->key_count, sizeof(pak_key));
    a->glyphs = table(base, size, h->glyphs, h->glyph_count, sizeof(pak_glyph));
    const pak_font *fonts = table(base, size, h->fonts, h->font_count, sizeof(pak_font));
    const eng_ground *layers = table(base, size, h->ground, h->ground_count, sizeof(eng_ground));
    const eng_skin_vertex *skin = table(base, size, h->skin_vertices, h->skin_vertex_count, sizeof(eng_skin_vertex));

    if (h->ground_count < 10 || !h->font_count) die("game.pak: ground textures or fonts are missing");
    memcpy(a->ground, layers, sizeof a->ground);
    eng_grass_set(h->grass_texture, h->grass_normal_texture);
    eng_noise_set(h->noise_texture);
    for (int i = 0; i < FONT_COUNT; i++) {
        a->fonts[i] = &fonts[0];
        for (u32 k = 0; k < h->font_count; k++) if (!strncmp(fonts[k].name, i == FONT_UI ? "ui" : i == FONT_MONO ? "mono" : "head", 16)) a->fonts[i] = &fonts[k];
    }
    const u32 meshes = eng_scene_get()->mesh_count;
    for (u32 i = 0; i < h->model_count; i++) {
        const pak_model *m = &a->models[i];
        if ((u64)m->first_part + m->part_count > h->part_count || m->skeleton >= (i32)h->skeleton_count) die("game.pak: damaged model table");
        for (u32 k = 0; k < m->part_count; k++) if (a->parts[m->first_part + k].mesh >= meshes) die("game.pak: damaged part table");
    }
    for (u32 i = 0; i < h->skeleton_count; i++) {
        const pak_skeleton *s = &a->skeletons[i];
        if (s->bone_count > MAX_BONES_PER_RIG || (u64)s->first_bone + s->bone_count > h->bone_count || (u64)s->first_clip + s->clip_count > h->clip_count)
            die("game.pak: damaged skeleton table");
        for (u32 k = 0; k < s->bone_count; k++) if (a->bones[s->first_bone + k].parent >= (i32)k) die("game.pak: bones are not in parent order");
        for (u32 k = 0; k < s->clip_count; k++) {
            const pak_clip *clip = &a->clips[s->first_clip + k];
            if (!clip->frame_count || (u64)clip->first_key + (u64)clip->frame_count * s->bone_count > h->key_count) die("game.pak: damaged clip table");
        }
    }
    if (h->skeleton_count > MAX_SKELETONS) die("game.pak: too many skeletons");
    for (u32 i = 0; i < h->skeleton_count; i++) {
        bone_pose local[MAX_BONES_PER_RIG], rest[MAX_BONES_PER_RIG];
        pose_sample((int)i, 0, 0, local);
        pose_global((int)i, local, 0, rest);
        for (u32 k = 0; k < a->skeletons[i].bone_count; k++) {
            const bone_pose *r = &rest[k];
            const quat q = { -r->rot.x, -r->rot.y, -r->rot.z, r->rot.w };
            rest_inverse[i][k] = (bone_pose){ v3_mul(quat_rotate(q, r->pos), -1 / r->scale), q, 1 / r->scale };
        }
    }
    int missing = 0;
    for (int i = 0; i < c->model_count; i++) {
        const int m = assets_model(c->models[i].id);
        a->model_of[i] = m < 0 ? NONE16 : (u16)m;
        if (m < 0 && missing++ < 5) log_msg("model '%s' is missing from game.pak", c->models[i].id);
    }
    if (missing) log_msg("%d models are missing from game.pak", missing);
    eng_skin_vertices_set(skin, h->skin_vertex_count);
}

static quat nlerp(quat a, quat b, float t) {
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t, r = 1 - t;
    quat q = { a.x * r + b.x * s, a.y * r + b.y * s, a.z * r + b.z * s, a.w * r + b.w * s };
    const float l = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w + 1e-12f);
    return (quat){ q.x * l, q.y * l, q.z * l, q.w * l };
}

void pose_blend(bone_pose *into, const bone_pose *other, int count, float t) {
    for (int i = 0; i < count; i++) {
        into[i].pos = v3_lerp(into[i].pos, other[i].pos, t);
        into[i].rot = nlerp(into[i].rot, other[i].rot, t);
        into[i].scale = lerpf(into[i].scale, other[i].scale, t);
    }
}

static bone_pose key_pose(const pak_key *k) {
    return (bone_pose){ { k->pos[0], k->pos[1], k->pos[2] }, { k->rot[0], k->rot[1], k->rot[2], k->rot[3] }, k->scale };
}

void pose_sample(int skeleton, const pak_clip *clip, float time, bone_pose *local) {
    const pak_skeleton *s = &g_assets.skeletons[skeleton];
    if (!clip) {
        for (u32 i = 0; i < s->bone_count; i++) {
            const pak_bone *b = &g_assets.bones[s->first_bone + i];
            local[i] = (bone_pose){ { b->pos[0], b->pos[1], b->pos[2] }, { b->rot[0], b->rot[1], b->rot[2], b->rot[3] }, b->scale };
        }
        return;
    }
    const float last = (float)(clip->frame_count - 1);
    float f = time * 30.0f;
    if (last < 1) f = 0;
    else if (clip->loop) { f = fmodf(f, last + 1); if (f < 0) f += last + 1; }
    else f = clampf(f, 0, last);
    const u32 f0 = minu((u32)f, clip->frame_count - 1), f1 = f0 + 1 < clip->frame_count ? f0 + 1 : clip->loop ? 0 : f0;
    const pak_key *a = &g_assets.keys[clip->first_key + f0 * s->bone_count], *b = &g_assets.keys[clip->first_key + f1 * s->bone_count];
    for (u32 i = 0; i < s->bone_count; i++) {
        local[i] = key_pose(&a[i]);
        const bone_pose next = key_pose(&b[i]);
        pose_blend(&local[i], &next, 1, f - (float)f0);
    }
}

void pose_global(int skeleton, const bone_pose *local, const quat *turns, bone_pose *global) {
    const pak_skeleton *s = &g_assets.skeletons[skeleton];
    for (u32 i = 0; i < s->bone_count; i++) {
        const i32 parent = g_assets.bones[s->first_bone + i].parent;
        if (parent < 0) { global[i] = local[i]; if (turns) global[i].rot = quat_mul(turns[i], global[i].rot); continue; }
        const bone_pose *p = &global[parent];
        global[i].pos = v3_add(p->pos, v3_mul(quat_rotate(p->rot, local[i].pos), p->scale));
        global[i].rot = quat_mul(p->rot, local[i].rot);
        if (turns) global[i].rot = quat_mul(turns[i], global[i].rot);
        global[i].scale = p->scale * local[i].scale;
    }
}

bone_pose pose_rigid(int skeleton, u32 bone, const bone_pose *global) {
    const bone_pose *g = &global[bone], *i = &rest_inverse[skeleton][bone];
    return (bone_pose){ v3_add(g->pos, v3_mul(quat_rotate(g->rot, i->pos), g->scale)), quat_mul(g->rot, i->rot), g->scale * i->scale };
}

void pose_matrices(int skeleton, int driver, const bone_pose *global, float *out) {
    const pak_skeleton *s = &g_assets.skeletons[skeleton];
    for (u32 i = 0; i < s->bone_count; i++, out += 12) {
        const pak_bone *b = &g_assets.bones[s->first_bone + i];
        const int from = skeleton == driver ? (int)i : maxi(skeleton_bone(driver, b->name), 0);
        const bone_pose *g = &global[from];
        const quat q = g->rot;
        const float k = g->scale;
        const float r[9] = {
            k * (1 - 2 * (q.y * q.y + q.z * q.z)), k * 2 * (q.x * q.y - q.z * q.w), k * 2 * (q.x * q.z + q.y * q.w),
            k * 2 * (q.x * q.y + q.z * q.w), k * (1 - 2 * (q.x * q.x + q.z * q.z)), k * 2 * (q.y * q.z - q.x * q.w),
            k * 2 * (q.x * q.z - q.y * q.w), k * 2 * (q.y * q.z + q.x * q.w), k * (1 - 2 * (q.x * q.x + q.y * q.y)) };
        const float t[3] = { g->pos.x, g->pos.y, g->pos.z };
        const float *m = b->inverse_bind;
        for (int row = 0; row < 3; row++) for (int col = 0; col < 4; col++)
            out[row * 4 + col] = r[row * 3] * m[col] + r[row * 3 + 1] * m[4 + col] + r[row * 3 + 2] * m[8 + col] + (col == 3 ? t[row] : 0);
    }
}
