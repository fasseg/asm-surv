#include "ui/screens.h"

void console_draw(void) {
    ui_modal(1);
    ui.typing = 1;
    if (ui.in->text[0]) {
        char t[33] = { 0 };
        size_t n = 0;                                          /* the key that opens the console types something too */
        for (const char *p = ui.in->text; *p && n < 32; p++) if (*p != '`' && *p != '^' && !((u8)p[0] == 0xc2 && (u8)p[1] == 0xb0) && !((u8)p[0] == 0xb0 && p > ui.in->text && (u8)p[-1] == 0xc2)) t[n++] = *p;
        if (n) console_text(t);
    }
    static const struct { int key; console_key ck; } keys[] = { { K_ENTER, CK_ENTER }, { 96, CK_ENTER }, { K_DELETE, CK_DELETE }, { K_LEFT, CK_LEFT }, { K_RIGHT, CK_RIGHT }, { K_HOME, CK_HOME },
        { K_END, CK_END }, { K_UP, CK_UP }, { K_DOWN, CK_DOWN }, { K_TAB, CK_TAB }, { K_PGUP, CK_PAGE_UP }, { K_PGDN, CK_PAGE_DOWN } };
    for (size_t i = 0; i < COUNT(keys); i++) if (ui_key_typed(keys[i].key)) console_key_press(keys[i].ck);
    if (ui_key_typed(K_BACKSPACE)) console_key_press(ui.ctrl ? CK_WORD_BACKSPACE : CK_BACKSPACE);
    if (ui.ctrl && ui_key(K_U)) console_key_press(CK_CLEAR_LINE);
    if (ui.wheel < 0) console_key_press(CK_PAGE_UP);
    if (ui.wheel > 0) console_key_press(CK_PAGE_DOWN);

    const float h = ui.h * 0.52f, size = 17, line = 21;
    ui_gradient((rect){ 0, 0, ui.w, h }, RGBA(9, 11, 12, 238), RGBA(14, 17, 18, 238), 0);
    ui_box((rect){ 0, h, ui.w, 2 }, C_ACCENT, 0);
    static const char *lines[64];
    const int max = mini((int)((h - 50) / line), 64), n = console_lines(lines, max);
    for (int i = 0; i < n; i++) {
        const char *s = lines[i];
        ui_mono(16, h - 42 - (float)(n - i) * line, size, s[0] == '>' ? C_ACCENT : C_TEXT, s);
    }
    int cursor = 0;
    const char *in = console_input(&cursor);
    ui_mono(16, h - 32, size, C_ACCENT, ">");
    ui_mono(34, h - 32, size, C_TEXT, in);
    if (eng_time_ns() / 500000000 % 2) ui_box((rect){ 34 + ui_mono_width(in, cursor, size), h - 32, 2, 20 }, C_ACCENT, 0);
    static const char *hits[12];
    const int k = in[0] ? console_suggestions(hits, 12) : 0;
    if (k > 0) {
        float w = 0;
        for (int i = 0; i < k; i++) w = maxf(w, ui_mono_width(hits[i], (int)strlen(hits[i]), 16));
        ui_box((rect){ 30, h + 6, w + 20, (float)k * 21 + 10 }, C_PANEL, 4);
        for (int i = 0; i < k; i++) ui_mono(40, h + 11 + (float)i * 21, 16, C_DIM, hits[i]);
    }
    ui_modal(0);
}
