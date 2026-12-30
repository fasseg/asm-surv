/* Dividing a stack: the number, its text and the slider in step, and where the part goes. */
#include "ui/split_math.h"
#include "ui/textedit.h"
#include <stdio.h>

static int failed;
#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); failed++; } } while (0)
#define SAME(a, b) do { if (strcmp((a), (b))) { printf("%s:%d: '%s' is not '%s'\n", __FILE__, __LINE__, (a), (b)); failed++; } } while (0)

static void typed(split *p, const char *text) { snprintf(p->text, sizeof p->text, "%s", text); split_typed(p); }

static void test_number(void) {
    split p;
    split_start(&p, 100); CHECK(p.most == 100 && p.n == 50); SAME(p.text, "50");
    split_start(&p, 3); CHECK(p.n == 1);
    split_start(&p, 2); CHECK(p.n == 1);
    split_start(&p, 65535); CHECK(p.n == 32767); SAME(p.text, "32767");
    split_start(&p, 100);
    typed(&p, "37"); CHECK(p.n == 37); SAME(p.text, "37");
    typed(&p, ""); CHECK(p.n == 0); SAME(p.text, "");              /* the next digit is on its way */
    typed(&p, "0"); CHECK(p.n == 0); SAME(p.text, "0");
    typed(&p, "007"); CHECK(p.n == 7); SAME(p.text, "007");
    typed(&p, "100"); CHECK(p.n == 100);
    typed(&p, "101"); CHECK(p.n == 100); SAME(p.text, "100");
    typed(&p, "9999999"); CHECK(p.n == 100); SAME(p.text, "100");
    split_slid(&p, 36.6f); CHECK(p.n == 37); SAME(p.text, "37");
    split_slid(&p, 0); CHECK(p.n == 1);
    split_slid(&p, 1e6f); CHECK(p.n == 100); SAME(p.text, "100");
    /* Somebody else takes from it, then puts something back */
    split_slid(&p, 60);
    split_count(&p, 80); CHECK(p.most == 80 && p.n == 60); SAME(p.text, "60");
    split_count(&p, 40); CHECK(p.most == 40 && p.n == 40); SAME(p.text, "40");
    split_count(&p, 90); CHECK(p.most == 90 && p.n == 40);
    typed(&p, ""); split_count(&p, 10); CHECK(p.n == 0); SAME(p.text, "");
}

static void test_digits(void) {
    char b[8];
    CHECK(text_digits(b, sizeof b, "a3 7g") == 2); SAME(b, "37");
    CHECK(text_digits(b, sizeof b, "wasd") == 0); SAME(b, "");
    CHECK(text_digits(b, sizeof b, "1234567890") == 7); SAME(b, "1234567");
    CHECK(text_digits(b, sizeof b, "\xc3\xbc" "5\xe2\x82\xac") == 1); SAME(b, "5");
}

/* What the moves promise is what the simulation then does */
static void test_places(void) {
    static content c;
    CHECK(!content_load(&c, "common/data"));
    int item = -1;
    for (int i = 0; i < c.item_count && item < 0; i++) if (c.items[i].kind == ITEM_MATERIAL && c.items[i].stack_max >= 50) item = i;
    int tool = -1;
    for (int i = 0; i < c.item_count && tool < 0; i++) if (c.items[i].stack_max == 1) tool = i;
    CHECK(item >= 0 && tool >= 0);
    const int most = c.items[item].stack_max;
    item_stack slots[4], st = stack_make(&c, item, 40, 50);
    split_move m[SPLIT_SLOTS];
    int fits;
    for (int i = 0; i < 4; i++) slots[i] = EMPTY_STACK;
    CHECK(split_free(slots, 4) == 0 && split_free(slots, 0) == -1);
    CHECK(split_over(&c, slots, 4, &st, 37, m, &fits) == 1 && fits == 37 && m[0].slot == 0 && m[0].n == 37);
    /* A matching stack comes before an earlier empty slot, what is too much for it goes on */
    slots[2] = stack_make(&c, item, most - 5, 80);
    CHECK(split_over(&c, slots, 4, &st, 5, m, &fits) == 1 && fits == 5 && m[0].slot == 2);
    CHECK(split_over(&c, slots, 4, &st, 37, m, &fits) == 2 && fits == 37 && m[0].slot == 2 && m[0].n == 5 && m[1].slot == 0 && m[1].n == 32);
    CHECK(split_free(slots, 4) == 0);
    slots[0] = slots[1] = slots[3] = stack_make(&c, tool, 1, 50);
    CHECK(split_free(slots, 4) == -1);
    CHECK(split_over(&c, slots, 4, &st, 37, m, &fits) == 1 && fits == 5);
    slots[2] = stack_make(&c, item, most, 80);
    CHECK(split_over(&c, slots, 4, &st, 1, m, &fits) == 0 && fits == 0);
    CHECK(split_over(&c, slots, 4, &st, 0, m, &fits) == 0 && fits == 0);
    CHECK(slots[2].count == most && st.count == 40);              /* only asked, nothing moved */
}

int main(void) {
    test_number();
    test_digits();
    test_places();
    printf(failed ? "%d checks failed\n" : "split: all good\n", failed);
    return failed != 0;
}
