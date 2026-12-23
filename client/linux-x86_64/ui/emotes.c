/* The wheel of emotes: hold B, push the mouse towards one, let go. Let go at once and it is a wave.
 * A tap on B stays what it was, the building window. */
#include "ui/screens.h"
#include <stdio.h>

#define HOLD 0.22f                   /* seconds, as for the list on Tab */
static float at = -1, dx, dy, shown;
static int open_, busy;              /* busy: cancelled, but the key is still down */

static int picked(void) {
    if (dx * dx + dy * dy < 30 * 30) return EMOTE_WAVE;
    const float turn = atan2f(dx, -dy) / (2 * PI_F);                    /* clockwise from the top */
    return (int)((turn < 0 ? turn + 1 : turn) * EMOTE_COUNT + 0.5f) % EMOTE_COUNT;
}

int emote_keys(const eng_input *in, int allowed) {
    const int down = in->keys_down[K_B >> 6] >> (K_B & 63) & 1;
    if (!allowed) { at = -1; open_ = 0; busy = down; return 0; }
    if (busy) { busy = down; return 0; }
    if (at < 0) {
        if (!ui_key(K_B)) return 0;
        at = g.time; dx = dy = 0; open_ = 0;
    }
    open_ = g.time - at >= HOLD;
    if (!down) {
        const int wheel = open_;
        at = -1; open_ = 0;
        if (wheel) { app_cmd(CMD_EMOTE, (u32)picked(), 0, 0); ui_beep(1); } else app_open(WIN_BUILD);
        return wheel;
    }
    if (!open_) return 0;
    if (ui_key(K_ESC) || in->buttons_pressed & 2) { at = -1; open_ = 0; busy = 1; ui_beep(4); return 1; }
    dx += in->mouse_dx; dy += in->mouse_dy;
    const float l = sqrtf(dx * dx + dy * dy);
    if (l > 120) { dx *= 120 / l; dy *= 120 / l; }                      /* so that turning back takes no more than turning there */
    return 1;
}

/* An arc over the top is two, one on each side of it */
static void ring(float cx, float cy, float r, float width, float from, float to, color c) {
    if (from < 0) { ui_arc(cx, cy, r, width, from + 1, 1, c); from = 0; }
    ui_arc(cx, cy, r, width, from, to, c);
}

void emote_draw(void) {
    shown = clampf(shown + (open_ ? ui.dt : -ui.dt) * 9, 0, 1);
    if (shown <= 0.01f) return;
    static int last;
    if (open_) last = picked();
    const float cx = ui.w * 0.5f, cy = ui.h * 0.5f, r = 150 + 20 * shown, part = 1.0f / EMOTE_COUNT, gap = 0.006f;
    for (int i = 0; i < EMOTE_COUNT; i++) {
        const float mid = (float)i * part, a = mid * 2 * PI_F;
        const int on = i == last;
        ring(cx, cy, r + 52, 104, mid - part * 0.5f + gap, mid + part * 0.5f - gap, fade(on ? C_HOVER : C_PANEL, shown));
        if (on) ring(cx, cy, r + 57, 4, mid - part * 0.5f + gap, mid + part * 0.5f - gap, fade(C_ACCENT, shown));
        char name[24];
        snprintf(name, sizeof name, "%s", emote_names[i]);
        name[0] = (char)(name[0] - 32);
        ui_text(cx + sinf(a) * r, cy - cosf(a) * r - 11, 20, fade(on ? C_TEXT : C_DIM, shown), CENTER, name);
    }
    const char *const how = "Let go of B to do it,  Esc to leave it";
    const float w = ui_width(how, 16) + 24, y = cy + r + 72;
    ui_box((rect){ cx - w * 0.5f, y - 4, w, 28 }, fade(RGBA(10, 12, 13, 150), shown), 3);
    ui_text(cx, y, 16, fade(C_TEXT, shown), CENTER, how);
}
