#include "ui/split_math.h"
#include <stdio.h>

static void write_text(split *p) { snprintf(p->text, sizeof p->text, "%d", p->n); }

void split_start(split *p, int count) {
    p->most = maxi(count, 1);
    p->n = maxi(count / 2, 1);
    write_text(p);
}

void split_typed(split *p) {
    int n = 0;
    for (const char *s = p->text; *s >= '0' && *s <= '9' && n <= p->most; s++) n = n * 10 + (*s - '0');
    p->n = mini(n, p->most);
    if (n > p->most) write_text(p);
}

void split_slid(split *p, float to) {
    p->n = clampi((int)roundf(to), 1, p->most);
    write_text(p);
}

void split_count(split *p, int count) {
    p->most = maxi(count, 1);
    if (p->n > p->most) { p->n = p->most; write_text(p); }
}

int split_free(const item_stack *slots, int count) {
    for (int i = 0; i < count; i++) if (stack_empty(&slots[i])) return i;
    return -1;
}

/* The simulation's own rule on a copy, then read off what changed */
int split_over(const content *c, const item_stack *slots, int count, const item_stack *st, int n, split_move out[SPLIT_SLOTS], int *fits) {
    item_stack after[SPLIT_SLOTS], part = *st;
    int moves = 0;
    *fits = 0;
    count = mini(count, SPLIT_SLOTS);
    if (stack_empty(st) || n < 1) return 0;
    memcpy(after, slots, sizeof *after * (size_t)count);
    part.count = (u16)mini(n, st->count);
    slots_add(c, after, count, &part);
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < count; i++) {
        const int fresh = stack_empty(&slots[i]), more = stack_empty(&after[i]) ? 0 : after[i].count - (fresh ? 0 : slots[i].count);
        if (more <= 0 || fresh != pass) continue;
        out[moves++] = (split_move){ i, more };
        *fits += more;
    }
    return moves;
}
