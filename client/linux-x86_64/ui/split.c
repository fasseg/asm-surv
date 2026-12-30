/* The box that divides a stack: a middle click on it in the bag or in what is open. */
#include "ui/screens.h"
#include "ui/split_math.h"
#include <stdio.h>

static u32 of = NONE32, crate; static u16 item; static u8 material;      /* which slot, in which container, and what lay in it */
static split part; static float px, py; static int focus, slid;

void split_close(void) { of = NONE32; focus = slid = 0; }
int split_escape(void) { const int open = of != NONE32; split_close(); return open; }

void split_open(sim *s, u32 slot) {
    const item_stack *const st = slot_ptr(s, g.me, slot);
    if (!st || stack_empty(st) || st->count < 2) return;
    of = slot; crate = me()->open_container; item = st->item; material = st->material;
    split_start(&part, st->count);
    px = ui.mx; py = ui.my;
    slid = 0;
    ui_beep(1);
}

/* The slots on one side: of the bag, or of what is open. 0: nothing is */
static const item_stack *side(const sim *s, int bag, int *count) {
    if (bag) { *count = BAG_SLOTS; return me()->bag; }
    const container *const k = me()->open_container < MAX_CONTAINERS ? &s->containers[me()->open_container] : 0;
    if (!k || !k->used) return 0;
    *count = k->slots;
    return k->slot;
}

void split_draw(sim *s) {
    if (of == NONE32) return;
    /* The world goes on below the box, and online others have their hands in the same chest */
    const item_stack *const st = slot_ptr(s, g.me, of);
    if (!st || stack_empty(st) || st->count < 2 || st->item != item || st->material != material || (of >= 200 && crate != me()->open_container)) { split_close(); return; }
    split_count(&part, st->count);

    const int in_bag = of < BAG_SLOTS;
    int here_count = 0, there_count = 0, fits = 0;
    const item_stack *const here = side(s, in_bag, &here_count), *const there = side(s, !in_bag, &there_count);
    split_move moves[SPLIT_SLOTS];
    const float w = 420, h = 214;
    const rect r = { clampf(px - w * 0.5f, 8, maxf(ui.w - w - 8, 8)), py + 36 + h < ui.h ? py + 36 : maxf(py - 36 - h, 8), w, h };
    ui_modal(1);
    ui_box((rect){ 0, 0, ui.w, ui.h }, RGBA(5, 7, 9, 70), 0);
    ui_box(r, RGBA(14, 16, 18, 255), 2);
    ui_panel(r);
    ui_model_icon((rect){ r.x + 14, r.y + 12, 48, 48 }, s->c->items[item].model, 0xffffffff);
    ui_fit(r.x + 74, r.y + 14, w - 96, 20, C_TEXT, s->c->items[item].name);
    ui_text(r.x + 74, r.y + 39, 14, C_DIM, LEFT, "Enter splits, Esc closes");

    /* The keyboard belongs to the number all the time, also after a click elsewhere */
    if (slid && !(ui.down & 1)) focus = slid = 0; else focus = 1;
    char before[sizeof part.text];
    memcpy(before, part.text, sizeof before);
    const int enter = ui_field_as((rect){ r.x + 18, r.y + 72, 96, 36 }, part.text, sizeof part.text, &focus, "", FIELD_DIGITS | FIELD_ALL);
    ui_typing();
    if (strcmp(before, part.text)) split_typed(&part);
    ui_textf(r.x + 124, r.y + 80, 16, C_DIM, LEFT, "of %d", part.most);
    float to = (float)part.n;
    if (ui_slider((rect){ r.x + 204, r.y + 74, w - 230, 32 }, &to, 1, (float)part.most)) { split_slid(&part, to); slid = 1; }

    const int empty = here ? split_free(here, here_count) : -1, count = there ? split_over(s->c, there, there_count, st, part.n, moves, &fits) : 0;
    const int can_split = part.n > 0 && part.n < part.most && empty >= 0, can_move = part.n > 0 && fits == part.n;
    char why[80] = "";
    if (!part.n) snprintf(why, sizeof why, "How many?");
    else if (part.n == part.most) snprintf(why, sizeof why, "That is all of it, nothing would stay to split");
    else if (empty < 0) snprintf(why, sizeof why, in_bag ? "No free slot in the bag to split it into" : "No free slot in there to split it into");
    if (there && part.n && !can_move) snprintf(why, sizeof why, fits ? in_bag ? "There is room for %d in there" : "There is room for %d in the bag" : in_bag ? "No room in there" : "No room in the bag", fits);
    ui_fit(r.x + 18, r.y + 118, w - 36, 14, C_DIM, why);

    const int buttons = there ? 3 : 2;
    const float bw = (w - 36 - 10 * (float)(buttons - 1)) / (float)buttons, by = r.y + h - 62;
    int done = 0;
    if (ui_button((rect){ r.x + 18, by, bw, 42 }, "Split", can_split) || (enter && can_split)) { app_cmd(CMD_MOVE_STACK, of, (in_bag ? 0 : 200) + (u32)empty, (u32)part.n); done = 1; }
    else if (enter) ui_beep(2);
    if (there && !done && ui_button((rect){ r.x + 18 + bw + 10, by, bw, 42 }, "Move over", can_move)) {
        for (int i = 0; i < count; i++) app_cmd(CMD_MOVE_STACK, of, (in_bag ? 200 : 0) + (u32)moves[i].slot, (u32)moves[i].n);
        done = 1;
    }
    if (!done && ui_button((rect){ r.x + w - 18 - bw, by, bw, 42 }, "Drop", part.n > 0)) { app_cmd(CMD_DROP_STACK, of, 0, (u32)part.n); done = 1; }
    if (done || (ui.pressed & 1 && !ui_hover(r))) split_close();
    ui_modal(0);
}
