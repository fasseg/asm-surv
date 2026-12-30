#include "ui/ui.h"
#include "ui/textedit.h"
#include <stdio.h>

ui_state ui;
static eng_quad quads[ENG_MAX_QUADS];
static u32 count, clip_stack[8], clip_depth;
static int modal_now, modal_before, modal_layer;
static u32 active, hovered, hovered_before;
static u32 buttons_before;
static int typing_next;
static char tip_title[96], tip_body[1200];
static color tip_color;
static void (*sound)(int);

void ui_sound(void (*play)(int kind)) { sound = play; }
void ui_beep(int kind) { if (sound) sound(kind); }

static eng_quad *push(rect r, color a, color b, u32 kind) {
    static eng_quad spare;
    if (count >= ENG_MAX_QUADS) return &spare;
    eng_quad *q = &quads[count++];
    const float s = ui.scale;
    *q = (eng_quad){ r.x * s, r.y * s, (r.x + r.w) * s, (r.y + r.h) * s, 0, 0, 1, 1, a, b, 0, kind, 0, 0, 0, 0 };
    if (clip_depth) q->kind |= (clip_stack[clip_depth - 1] + 1) << 8;
    return q;
}

void ui_begin(const eng_input *in, float width, float height, float scale, float dt, int interactive) {
    ui.scale = height / 1080.0f * scale;
    ui.w = width / ui.scale;
    ui.h = height / ui.scale;
    ui.dt = dt;
    ui.now += dt;
    ui.in = in;
    if (interactive) {
        ui.mx = in->mouse_x / ui.scale;
        ui.my = in->mouse_y / ui.scale;
        ui.wheel = in->wheel;
        ui.down = in->buttons;
    } else { ui.mx = ui.my = -1e5f; ui.wheel = 0; ui.down = 0; }
    ui.pressed = interactive ? in->buttons_pressed | (ui.down & ~buttons_before) : 0;
    ui.released = buttons_before & ~ui.down;
    buttons_before = ui.down;
    ui.shift = (in->keys_down[0] >> 42 & 1) | (in->keys_down[0] >> 54 & 1);
    ui.ctrl = (in->keys_down[0] >> 29 & 1) | (in->keys_down[97 >> 6] >> (97 & 63) & 1);
    ui.mouse_used = 0;
    ui.typing = typing_next;
    typing_next = 0;
    if (!(ui.down & 1) && !(ui.released & 1)) active = 0;
    hovered_before = hovered;
    hovered = 0;
    count = clip_depth = 0;
    modal_before = modal_now;
    modal_now = modal_layer = 0;
    tip_title[0] = tip_body[0] = 0;
}

void ui_modal(int on) { modal_layer = on; if (on) modal_now = 1; }

void ui_typing(void) { ui.typing = typing_next = 1; }

int ui_key(int k) { return !!(ui.in->keys_pressed[k >> 6] >> (k & 63) & 1); }
int ui_key_typed(int k) { return !!(ui.in->keys_typed[k >> 6] >> (k & 63) & 1); }

void ui_gradient(rect r, color top, color bottom, float radius) { push(r, top, bottom, ENG_QUAD_BOX)->radius = minf(radius, minf(r.w, r.h) * 0.5f) * ui.scale; }
void ui_across(rect r, color left, color right) { push(r, left, right, ENG_QUAD_BOX)->p1 = 1; }
void ui_box(rect r, color c, float radius) { ui_gradient(r, c, c, radius); }
void ui_border(rect r, color c, float radius, float width) {
    eng_quad *q = push(r, c, c, ENG_QUAD_BOX);
    q->radius = minf(radius, minf(r.w, r.h) * 0.5f) * ui.scale;
    q->border = maxf(width * ui.scale, 1);
}
void ui_glow(rect r, color c, float radius, float spread) {
    /* The quad itself cuts the glow off, so it is grown from the inside with a soft radius */
    for (int i = 3; i > 0; i--) {
        const float g = spread * (float)i / 3;
        ui_box((rect){ r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g }, fade(c, 0.12f), radius + g);
    }
}
void ui_panel(rect r) {
    ui_glow(r, RGBA(0, 0, 0, 255), 3, 14);
    ui_gradient(r, RGBA(20, 22, 24, 238), RGBA(11, 13, 14, 244), 2);
    ui_border(r, RGBA(120, 122, 116, 60), 2, 1);
    ui_across((rect){ r.x, r.y, r.w * 0.6f, 2 }, fade(C_ACCENT, 0.9f), fade(C_ACCENT, 0));
}
void ui_line(float x0, float y0, float x1, float y1, float width, color c) {
    eng_quad *q = push((rect){ x0, y0, x1 - x0, y1 - y0 }, c, c, ENG_QUAD_LINE);
    q->border = maxf(width * ui.scale, 1);
}
void ui_terrain(rect r, float x0, float z0, float x1, float z1, float water) {
    eng_quad *const q = push(r, RGBA(255, 255, 255, 255), RGBA(255, 255, 255, 255), ENG_QUAD_TERRAIN);
    q->u0 = x0; q->v0 = z0; q->u1 = x1; q->v1 = z1; q->p0 = water;
}
void ui_arc(float cx, float cy, float radius, float width, float from, float to, color c) {
    eng_quad *q = push((rect){ cx - radius, cy - radius, 2 * radius, 2 * radius }, c, c, ENG_QUAD_ARC);
    q->border = width * ui.scale;
    q->p0 = from;
    q->p1 = to;
}
void ui_image(rect r, u32 texture, const float uv[4], color c) {
    eng_quad *q = push(r, c, c, ENG_QUAD_IMAGE);
    q->texture = texture;
    q->u0 = uv[0]; q->v0 = uv[1]; q->u1 = uv[2]; q->v1 = uv[3];
    /* Icons are 128 texels wide, pick the mip that matches */
    q->p0 = maxf(log2f(128.0f / maxf(r.w * ui.scale, 1)), 0);
}
void ui_model_icon(rect r, int model, color c) {
    if (model < 0 || model >= MAX_MODELS || g_assets.model_of[model] == NONE16) { ui_box(r, fade(C_DIM, 0.3f), 4); return; }
    const pak_model *m = &g_assets.models[g_assets.model_of[model]];
    if (m->icon_texture != 0xffffffffu) ui_image(r, m->icon_texture, m->icon_uv, c);
}
void ui_bar(rect r, float value, color c) {
    ui_box(r, RGBA(8, 9, 10, 190), r.h * 0.5f);
    const float w = (r.w - 2) * clampf(value, 0, 1);
    if (w > 1) ui_box((rect){ r.x + 1, r.y + 1, w, r.h - 2 }, c, r.h * 0.5f);
}

/* --- text --- */
static u32 utf8(const char **s) {
    const u8 *p = (const u8 *)*s;
    u32 c = *p++;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    if (more) c &= 0x3fu >> more;
    while (more-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *s = (const char *)p;
    return c;
}

static const pak_glyph *glyph(const pak_font *f, u32 code) {
    const pak_glyph *g = g_assets.glyphs + f->first_glyph;
    u32 lo = 0, hi = f->glyph_count;
    while (lo < hi) {
        const u32 mid = (lo + hi) / 2;
        if (g[mid].codepoint < code) lo = mid + 1; else hi = mid;
    }
    if (lo < f->glyph_count && g[lo].codepoint == code) return &g[lo];
    return code == '?' ? 0 : glyph(f, '?');
}

static float measure(const pak_font *f, const char *s, const char *end, float size) {
    float w = 0;
    while (*s && s < end) { const pak_glyph *g = glyph(f, utf8(&s)); if (g) w += g->advance; }
    return w * size;
}

static int rim;
void ui_rim(int on) { rim = on; }

static float draw(const pak_font *f, float x, float y, float size, color c, const char *s, const char *end) {
    const float x0 = x, base = y + f->ascent * size, spread = f->spread_px * size * ui.scale / f->atlas_px;
    const char *const from = s;
    for (int edge = rim; edge >= 0; edge--) {        /* all the edges first, so that none lies on the letter before */
        x = x0; s = from;
        while (*s && s < end) {
            const pak_glyph *g = glyph(f, utf8(&s));
            if (!g) continue;
            if (g->x1 > g->x0 && c >> 24) {
                const color k = edge ? RGBA(8, 10, 11, (c >> 24) * 3 / 4) : c;
                eng_quad *q = push((rect){ x + g->x0 * size, base + g->y0 * size, (g->x1 - g->x0) * size, (g->y1 - g->y0) * size }, k, k, ENG_QUAD_GLYPH);
                q->u0 = g->u0; q->v0 = g->v0; q->u1 = g->u1; q->v1 = g->v1;
                q->texture = f->texture;
                q->p0 = spread;
                q->p1 = size * ui.scale < 20 ? 0.03f : 0.0f;    /* small text a touch bolder */
                if (rim) q->p1 += 0.03f;                         /* the edge eats into thin letters */
                if (edge) q->p1 += minf(1.15f * ui.scale / (2 * maxf(spread, 1)), 0.36f);     /* that many pixels wider, as far as the distance field reaches */
            }
            x += g->advance * size;
        }
    }
    return x - x0;
}

float ui_width(const char *s, float size) { return measure(g_assets.fonts[FONT_UI], s, s + strlen(s), size); }
float ui_mono_width(const char *s, int bytes, float size) { return measure(g_assets.fonts[FONT_MONO], s, s + bytes, size); }
float ui_mono(float x, float y, float size, color c, const char *s) { return draw(g_assets.fonts[FONT_MONO], x, y, size, c, s, s + strlen(s)); }
float ui_text(float x, float y, float size, color c, align a, const char *s) {
    if (a != LEFT) x -= ui_width(s, size) * (a == CENTER ? 0.5f : 1);
    return draw(g_assets.fonts[FONT_UI], x, y, size, c, s, s + strlen(s));
}
float ui_head(float x, float y, float size, float tracking, color c, align a, const char *s) {
    const pak_font *f = g_assets.fonts[FONT_HEAD];
    float w = 0;
    for (const char *p = s; *p;) { const pak_glyph *g = glyph(f, utf8(&p)); if (g) w += (g->advance + tracking) * size; }
    w = maxf(w - tracking * size, 0);
    if (a != LEFT) x -= w * (a == CENTER ? 0.5f : 1);
    for (const char *p = s; *p;) {
        const char *from = p;
        (void)utf8(&p);
        x += draw(f, x, y, size, c, from, p) + tracking * size;
    }
    return w;
}
float ui_textf(float x, float y, float size, color c, align a, const char *fmt, ...) {
    char s[512];
    va_list v;
    va_start(v, fmt);
    vsnprintf(s, sizeof s, fmt, v);
    va_end(v);
    return ui_text(x, y, size, c, a, s);
}
float ui_wrap_from(float x, float y, float indent, float width, float size, color c, const char *s) {
    const pak_font *f = g_assets.fonts[FONT_UI];
    const float line = size * 1.32f, y0 = y;
    while (*s) {
        const char *end = s, *fit = s;
        const float room = width - indent;
        for (;;) {                                         /* greedy, word by word */
            while (*end && *end != ' ' && *end != '\n') end++;
            if (measure(f, s, end, size) > room) break;
            fit = end;
            if (!*end || *end == '\n') break;
            end++;
        }
        if (fit == s && *s != '\n' && (indent <= 0 || measure(f, s, end, size) > width)) {   /* a word wider than the line is cut */
            do (void)utf8(&fit); while (fit < end && measure(f, s, fit, size) <= room);
            if (measure(f, s, fit, size) > room) { const char *p = fit; do p--; while (((u8)*p & 0xc0) == 0x80); if (p > s) fit = p; }
        }
        draw(f, x + indent, y, size, c, s, fit);
        y += line;
        s = fit;
        indent = 0;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    return y - y0;
}
float ui_wrap(float x, float y, float width, float size, color c, const char *s) { return ui_wrap_from(x, y, 0, width, size, c, s); }
/* One line, with dots where it had to be cut */
float ui_fit(float x, float y, float width, float size, color c, const char *s) {
    const pak_font *f = g_assets.fonts[FONT_UI];
    const char *end = s + strlen(s);
    if (measure(f, s, end, size) <= width) return draw(f, x, y, size, c, s, end);
    const float dots = ui_width("\u2026", size);
    while (end > s && measure(f, s, end, size) + dots > width) do end--; while (end > s && ((u8)*end & 0xc0) == 0x80);
    const float w = draw(f, x, y, size, c, s, end);
    return w + ui_text(x + w, y, size, c, LEFT, "\u2026");
}

/* --- interaction --- */
void ui_clip(rect r) {
    if (clip_depth) {                                      /* stay inside the outer one */
        const eng_quad *o = &quads[clip_stack[clip_depth - 1]];
        const float s = ui.scale, x1 = minf(r.x + r.w, o->x1 / s), y1 = minf(r.y + r.h, o->y1 / s);
        r.x = maxf(r.x, o->x0 / s);
        r.y = maxf(r.y, o->y0 / s);
        r.w = maxf(x1 - r.x, 0);
        r.h = maxf(y1 - r.y, 0);
    }
    if (clip_depth == COUNT(clip_stack) || count >= ENG_MAX_QUADS) return;
    push(r, 0, 0, ENG_QUAD_BOX);                           /* invisible, only its rectangle is used */
    clip_stack[clip_depth++] = count - 1;
}
void ui_unclip(void) { if (clip_depth) clip_depth--; }

static int inside(rect r) { return ui.mx >= r.x && ui.my >= r.y && ui.mx < r.x + r.w && ui.my < r.y + r.h; }

int ui_hover(rect r) {
    if (modal_before && !modal_layer) return 0;
    if (!inside(r)) return 0;
    if (clip_depth) {
        const eng_quad *o = &quads[clip_stack[clip_depth - 1]];
        const float x = ui.mx * ui.scale, y = ui.my * ui.scale;
        if (x < o->x0 || y < o->y0 || x >= o->x1 || y >= o->y1) return 0;
    }
    ui.mouse_used = 1;
    return 1;
}
int ui_click(rect r) { return ui_hover(r) && (ui.pressed & 1); }

static u32 id_of(rect r, const char *label) {
    const i32 v[4] = { (i32)r.x, (i32)r.y, (i32)r.w, (i32)r.h };
    return (hash_str(label ? label : "") ^ (u32)hash_bytes(v, sizeof v, 7)) | 1u;
}
static int hot(rect r, u32 id) {
    if (!ui_hover(r)) return 0;
    hovered = id;
    if (hovered_before != id) ui_beep(0);
    return 1;
}

float ui_ease(u32 key, float target, float speed) {
    static struct { u32 key, frame; float value; } slots[128];
    static u32 frame; static float at;
    if (at != ui.now) { at = ui.now; frame++; }
    int old = 0;
    for (int i = 0; i < (int)COUNT(slots); i++) {
        if (slots[i].key == key && slots[i].frame + 2 > frame) {
            slots[i].frame = frame;
            return slots[i].value += (target - slots[i].value) * (1 - expf(-ui.dt * speed));
        }
        if (slots[i].frame < slots[old].frame) old = i;
    }
    slots[old].key = key; slots[old].frame = frame; slots[old].value = 0;
    return 0;
}

int ui_item(rect r, const char *label, int enabled, int selected) {
    const u32 id = id_of(r, label);
    const int h = enabled && hot(r, id), hit = h && (ui.pressed & 1);
    const float t = ui_ease(id ^ 0x5eedu, h || selected ? 1 : 0, 14), size = r.h * 0.74f;
    ui_across((rect){ r.x - 26, r.y, (r.w + 26) * t, r.h }, fade(C_ACCENT, 0.24f * t), fade(C_ACCENT, 0));
    ui_box((rect){ r.x - 26, r.y + r.h * 0.5f * (1 - t), 3, r.h * t }, C_ACCENT, 0);
    ui_head(r.x + 10 * t, r.y + (r.h - size * 1.2f) * 0.5f, size, 0.045f, enabled ? h || selected ? RGBA(255, 244, 226, 255) : RGBA(214, 209, 196, 235) : fade(C_DIM, 0.4f), LEFT, label);
    if (hit) ui_beep(1);
    return hit;
}

int ui_button(rect r, const char *label, int enabled) {
    const u32 id = id_of(r, label);
    const int h = enabled && hot(r, id);
    const int hit = h && (ui.pressed & 1);
    const float t = ui_ease(id ^ 0xb077u, h, 16);
    ui_gradient(r, RGBA(44, 47, 49, 225), RGBA(31, 34, 36, 225), 2);
    if (t > 0.01f) ui_gradient(r, fade(RGBA(196, 116, 42, 235), t), fade(RGBA(150, 82, 26, 235), t), 2);
    ui_border(r, h ? C_ACCENT : RGBA(130, 131, 124, 70), 2, 1);
    const float size = minf(20, r.h * 0.52f);
    ui_text(r.x + r.w * 0.5f, r.y + (r.h - size * 1.2f) * 0.5f, size, enabled ? h ? RGBA(255, 250, 240, 255) : C_TEXT : fade(C_DIM, 0.55f), CENTER, label);
    if (hit) ui_beep(1);
    return hit;
}

int ui_tab(rect r, const char *label, int selected) {
    const int h = hot(r, id_of(r, label));
    const float t = ui_ease(id_of(r, label) ^ 0x7abu, selected ? 1 : h ? 0.35f : 0, 14);
    ui_box((rect){ r.x + r.w * 0.5f * (1 - t), r.y + r.h - 3, r.w * t, 3 }, fade(C_ACCENT, 0.3f + 0.7f * t), 0);
    const float size = minf(25, r.h * 0.6f);
    ui_head(r.x + r.w * 0.5f, r.y + (r.h - size * 1.2f) * 0.5f, size, 0.04f, selected ? C_TEXT : h ? C_ACCENT : C_DIM, CENTER, label);
    if (h && ui.pressed & 1 && !selected) { ui_beep(1); return 1; }
    return 0;
}

int ui_check(rect r, const char *label, int *value) {
    const int h = hot(r, id_of(r, label));
    const rect b = { r.x, r.y + (r.h - 20) * 0.5f, 20, 20 };
    ui_box(b, h ? C_HOVER : C_SLOT, 3);
    ui_border(b, h ? C_ACCENT : C_LINE, 3, 1);
    if (*value) ui_box((rect){ b.x + 5, b.y + 5, 10, 10 }, C_ACCENT, 2);
    ui_text(r.x + 30, r.y + (r.h - 21) * 0.5f, 17, C_TEXT, LEFT, label);
    if (h && ui.pressed & 1) { *value = !*value; ui_beep(1); return 1; }
    return 0;
}

int ui_slider(rect r, float *value, float lo, float hi) {
    const u32 id = id_of(r, "slider");
    const int h = hot(r, id);
    if (h && ui.pressed & 1) active = id;
    const float mid = r.y + r.h * 0.5f, t = clampf((*value - lo) / (hi - lo), 0, 1);
    ui_box((rect){ r.x, mid - 2, r.w, 4 }, RGBA(70, 74, 76, 255), 2);
    ui_box((rect){ r.x, mid - 2, r.w * t, 4 }, C_ACCENT, 2);
    ui_box((rect){ r.x + r.w * t - 7, mid - 7, 14, 14 }, h || active == id ? C_TEXT : C_DIM, 7);
    if (active != id) return 0;
    const float next = lerpf(lo, hi, clampf((ui.mx - r.x) / r.w, 0, 1));
    if (next == *value) return 0;
    *value = next;
    return 1;
}

/* The one field that has the keyboard. A copied text stays within the game: the engine has no clipboard. */
static struct { const char *of; text_edit e; float shift, touched, clicked; int drag; } field;
static char clip[512];

/* Where a byte of the text is drawn, and the byte closest to a place. A masked text shows a dot for every letter. */
static float field_at(const char *s, int byte, float size, int mask) {
    if (!mask) return measure(g_assets.fonts[FONT_UI], s, s + byte, size);
    int n = 0;
    for (int i = 0; i < byte; i++) n += ((u8)s[i] & 0xc0) != 0x80;
    return (float)n * ui_width("\u2022", size);
}
static int field_byte(const char *s, float x, float size, int mask) {
    float before = 0;
    for (const char *p = s; *p;) {
        const char *next = p;
        (void)utf8(&next);
        const float to = field_at(s, (int)(next - s), size, mask);
        if (x < (before + to) * 0.5f) return (int)(p - s);
        before = to;
        p = next;
    }
    return (int)strlen(s);
}

static void field_insert(char *buffer, int size, const char *text, u32 flags) {
    char digits[64];
    if (flags & FIELD_DIGITS) { if (!text_digits(digits, sizeof digits, text)) return; text = digits; }
    te_insert(&field.e, buffer, size, text);
}

static void field_keys(char *buffer, int size, u32 flags) {
    const int mask = !!(flags & FIELD_MASKED);
    static const struct { u8 key, plain, word; } keys[] = { { 105, TE_LEFT, TE_WORD_LEFT }, { 106, TE_RIGHT, TE_WORD_RIGHT }, { 102, TE_HOME, TE_HOME }, { 107, TE_END, TE_END },
        { 14, TE_BACKSPACE, TE_WORD_BACKSPACE }, { 111, TE_DELETE, TE_WORD_DELETE } };
    text_edit *const e = &field.e;
    for (size_t i = 0; i < COUNT(keys); i++) if (ui_key_typed(keys[i].key)) { te_apply(e, buffer, (text_op)(ui.ctrl ? keys[i].word : keys[i].plain), ui.shift); field.touched = ui.now; }
    const int alt_gr = ui.in->keys_down[100 >> 6] >> (100 & 63) & 1;
    int from, to;
    if (ui.ctrl && !alt_gr) {
        if (ui_key(30)) te_apply(e, buffer, TE_ALL, 0);                                     /* A C X V U */
        if ((ui_key(46) || ui_key(45)) && !mask && te_selection(e, &from, &to)) {
            snprintf(clip, sizeof clip, "%.*s", mini(to - from, (int)sizeof clip - 1), buffer + from);
            if (ui_key(45)) te_apply(e, buffer, TE_BACKSPACE, 0);
        }
        if (ui_key(47)) field_insert(buffer, size, clip, flags);
        if (ui_key(22)) { buffer[0] = 0; te_fix(e, buffer); }
        return;
    }
    if (ui.in->text[0]) { field_insert(buffer, size, ui.in->text, flags); field.touched = ui.now; }
}

int ui_field_as(rect r, char *buffer, int size, int *focus, const char *placeholder, u32 flags) {
    const int h = ui_hover(r), mask = !!(flags & FIELD_MASKED);
    const float ts = minf(18, r.h * 0.55f), y = r.y + (r.h - ts * 1.25f) * 0.5f, x = r.x + 10, room = r.w - 20;
    if (ui.pressed & 1) *focus = h;
    if (modal_before && !modal_layer) *focus = 0;             /* a box lies over it, and that may have a field of its own */
    if (*focus && field.of != buffer) {
        field.of = buffer; field.shift = 0; field.touched = ui.now; field.clicked = -1; field.drag = 0;
        field.e.cursor = field.e.anchor = (int)strlen(buffer);
        if (flags & FIELD_ALL) field.e.anchor = 0;
    }
    if (!*focus && field.of == buffer) field.of = 0;
    ui_box(r, *focus ? RGBA(28, 31, 34, 240) : C_SLOT, 3);
    ui_border(r, flags & FIELD_WRONG ? C_BAD : *focus ? C_ACCENT : h ? C_DIM : C_LINE, 3, 1);
    int enter = 0, from = 0, to = 0;
    float shift = 0;
    if (*focus) {
        text_edit *const e = &field.e;
        ui_typing();
        te_fix(e, buffer);
        if (h && ui.pressed & 1) {
            e->cursor = field_byte(buffer, ui.mx - x + field.shift, ts, mask);
            if (!ui.shift) e->anchor = e->cursor;
            field.drag = 1;
            if (field.clicked >= 0 && ui.now - field.clicked < 0.35f) { te_apply(e, buffer, mask ? TE_ALL : TE_WORD, 0); field.drag = 0; }
            field.clicked = field.touched = ui.now;
        } else if (field.drag && ui.down & 1) e->cursor = field_byte(buffer, ui.mx - x + field.shift, ts, mask);
        else field.drag = 0;
        field_keys(buffer, size, flags);
        const float at = field_at(buffer, e->cursor, ts, mask), full = field_at(buffer, (int)strlen(buffer), ts, mask);
        field.shift = clampf(clampf(field.shift, at - room, at), 0, maxf(full - room, 0));
        shift = field.shift;
        te_selection(e, &from, &to);
        enter = ui_key(28) || ui_key(96);
        if (enter || ui_key(1)) { *focus = 0; field.of = 0; }
    }
    ui_clip((rect){ x - 2, r.y, room + 4, r.h });
    if (to > from) { const float a = field_at(buffer, from, ts, mask), b = field_at(buffer, to, ts, mask); ui_box((rect){ x + a - shift, y - 1, b - a, ts * 1.3f }, RGBA(186, 108, 38, 170), 1); }
    if (!*buffer) ui_text(x, y, ts, fade(C_DIM, *focus ? 0.4f : 0.7f), LEFT, placeholder);
    else if (mask) { float mx = x - shift; for (const char *p = buffer; *p;) { (void)utf8(&p); mx += ui_text(mx, y, ts, C_TEXT, LEFT, "\u2022"); } }
    else ui_text(x - shift, y, ts, C_TEXT, LEFT, buffer);
    if (*focus && fmodf(ui.now - field.touched, 1) < 0.55f) ui_box((rect){ x + field_at(buffer, field.e.cursor, ts, mask) - shift, y, 2, ts * 1.2f }, C_ACCENT, 0);
    ui_unclip();
    return enter;
}
int ui_field(rect r, char *buffer, int size, int *focus, const char *placeholder) { return ui_field_as(r, buffer, size, focus, placeholder, 0); }

float ui_scroll(rect r, float *offset, float full) {
    const float most = maxf(full - r.h, 0);
    if (ui_hover(r)) *offset += ui.wheel * 5;
    if (most > 0) {
        const float len = maxf(r.h * r.h / full, 30), room = r.h - len;
        const rect track = { r.x + r.w - 7, r.y, 7, r.h };
        const u32 id = id_of(r, "scroll");
        if (ui_hover(track) && ui.pressed & 1) active = id;
        if (active == id) *offset = (ui.my - r.y - len * 0.5f) / room * most;
        *offset = clampf(*offset, 0, most);
        ui_box((rect){ track.x + 1, r.y + room * *offset / most, 5, len }, active == id ? C_ACCENT : C_LINE, 2);
    }
    *offset = clampf(*offset, 0, most);
    ui_clip((rect){ r.x, r.y, r.w - (most > 0 ? 9 : 0), r.h });
    return r.y - *offset;
}
void ui_scroll_end(void) { ui_unclip(); }

void ui_tooltip(const char *title, color c, const char *body) {
    snprintf(tip_title, sizeof tip_title, "%s", title);
    snprintf(tip_body, sizeof tip_body, "%s", body ? body : "");
    tip_color = c;
}

void ui_end(int cursor) {
    clip_depth = 0;
    if (tip_title[0]) {
        const float width = 340, th = ui_wrap(0, 0, width - 24, 19, 0, tip_title), bh = tip_body[0] ? ui_wrap(0, 0, width - 24, 15, 0, tip_body) + 6 : 0;
        rect r = { ui.mx + 20, ui.my + 14, width, th + bh + 20 };
        if (r.x + r.w > ui.w - 8) r.x = ui.mx - r.w - 12;
        r.y = maxf(minf(r.y, ui.h - r.h - 8), 8);
        ui_panel(r);
        ui_wrap(r.x + 12, r.y + 10, width - 24, 19, tip_color, tip_title);
        if (bh > 0) ui_wrap(r.x + 12, r.y + 14 + th, width - 24, 15, C_TEXT, tip_body);
    }
    if (cursor) {
        const float x = ui.mx, y = ui.my;
        for (int i = 0; i < 2; i++) {                      /* dark outline, then the arrow */
            const color c = i ? C_TEXT : RGBA(0, 0, 0, 220);
            const float w = i ? 2.5f : 5.5f;
            ui_line(x, y, x, y + 19, w, c);
            ui_line(x, y, x + 13.5f, y + 13.5f, w, c);
            ui_line(x, y + 19, x + 13.5f, y + 13.5f, w, c);
        }
    }
    eng_quads_set(quads, count);
}
