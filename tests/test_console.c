#include "core/cvar.h"
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fails;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); g_fails++; } } while (0)

static float v_speed, v_count, v_flag, v_god, v_build, v_fov;
static int g_changes, g_calls, g_argc;
static char g_last[128];
static void changed(void) { g_changes++; }
static const cvar vars[] = {
    { "p_speed", "walking speed", &v_speed, 4.5f, 0, 10, CVAR_SAVE, changed },
    { "p_count", "a whole number", &v_count, 3, 1, 9, CVAR_INT | CVAR_SAVE, 0 },
    { "p_flag", "a switch", &v_flag, 0, 0, 1, CVAR_BOOL, 0 },
    { "ch_god", "no damage", &v_god, 0, 0, 1, CVAR_BOOL | CVAR_CHEAT, 0 },
    { "build_number", "constant", &v_build, 7, 0, 100, CVAR_READONLY, 0 },
    { "r_fov", "field of view", &v_fov, 80, 50, 120, CVAR_SAVE, 0 },
};
static void c_give(int argc, const char **argv) {
    g_calls++;
    g_argc = argc;
    snprintf(g_last, sizeof g_last, "%s", argc > 1 ? argv[argc - 1] : "");
}
static int complete_items(int i, const char **out) {
    static const char *const items[] = { "iron_ore", "iron_ingot", "stone", "wooden club" };
    if (i >= (int)COUNT(items)) return 0;
    *out = items[i];
    return 1;
}
static const char *input(void) { return console_input(0); }
static void type(const char *s) { console_key_press(CK_CLEAR_LINE); console_text(s); }
static const char *last_line(void) { const char *l[4]; const int n = console_lines(l, 4); return n ? l[n - 1] : ""; }

static void test_exec(void) {
    CHECK(v_speed == 4.5f && v_fov == 80);
    CHECK(!console_exec("p_speed 6") && v_speed == 6 && g_changes == 1);
    CHECK(!console_exec("p_speed 6") && g_changes == 1);
    CHECK(!console_exec("set p_speed 99") && v_speed == 10);
    CHECK(console_exec("p_speed abc") == -1 && v_speed == 10);
    CHECK(console_exec("p_speed nan") == -1 && console_exec("p_speed 1e999") == -1);
    CHECK(!console_exec("p_count 4.6; p_flag on") && v_count == 5 && v_flag == 1);
    CHECK(!console_exec("toggle p_flag") && v_flag == 0);
    CHECK(!console_exec("reset p_speed") && v_speed == 4.5f);
    CHECK(!console_exec("p_speed") && strstr(last_line(), "p_speed = 4.5"));
    CHECK(console_exec("build_number 1") == -1 && v_build == 7);
    CHECK(cvar_set("nope", 1) == -1 && !cvar_set("P_SPEED", 5) && v_speed == 5);
    /* Cheats */
    CHECK(console_exec("ch_god 1") == -1 && v_god == 0);
    CHECK(console_exec("give x") == -1 && !g_calls);
    console_cheats(1);
    CHECK(!console_exec("ch_god 1") && v_god == 1);
    /* Quotes, separators, escapes */
    CHECK(!console_exec("give a \"b; c\" \"say \\\"hi\\\"\"") && g_calls == 1 && g_argc == 4 && !strcmp(g_last, "say \"hi\""));
    CHECK(!console_exec("give \"\"") && g_argc == 2);
    CHECK(!console_exec("give 1;give 2 ; ;; give 3") && g_calls == 5);
    CHECK(console_exec("give \"open") == -1 && g_calls == 5);
    CHECK(!console_exec("# comment give") && !console_exec("  // x") && !console_exec(""));
    CHECK(console_exec("bogus; give 1") == -1 && g_calls == 6);
    char many[1000] = "give";
    for (int i = 0; i < 200; i++) strcat(many, " 1");
    CHECK(console_exec(many) == -1);
    /* Aliases, also recursive ones */
    CHECK(!console_exec("alias two \"give 1; give\"; two last") && !strcmp(g_last, "last") && g_calls == 8);
    CHECK(console_exec("alias set x") == -1);
    CHECK(!console_exec("alias loop \"loop; loop\"") && console_exec("loop") == -1);
    CHECK(!console_exec("give fine"));
    CHECK(!console_exec("alias loop \"\"") && console_exec("loop") == -1);
    console_cheats(0);
    CHECK(v_god == 0);
}

static void test_edit(void) {
    type("aé漢b");
    int cur;
    console_input(&cur);
    CHECK(cur == 7);
    console_key_press(CK_LEFT); console_key_press(CK_BACKSPACE);
    CHECK(!strcmp(input(), "aéb"));
    console_key_press(CK_LEFT); console_key_press(CK_DELETE);
    CHECK(!strcmp(input(), "ab"));
    console_key_press(CK_HOME); console_key_press(CK_BACKSPACE); console_text("x\n\t\xff\xc3");
    CHECK(!strcmp(input(), "xab"));
    type("one two  "); console_key_press(CK_WORD_BACKSPACE);
    CHECK(!strcmp(input(), "one "));
    for (int i = 0; i < 2000; i++) console_text("é");
    CHECK(strlen(input()) < 1024 && strlen(input()) % 2 == 0);
    /* History */
    type("echo first"); console_key_press(CK_ENTER);
    CHECK(!strcmp(input(), "") && !strcmp(last_line(), "first"));
    type("echo second"); console_key_press(CK_ENTER);
    type("draft");
    console_key_press(CK_UP); CHECK(!strcmp(input(), "echo second"));
    console_key_press(CK_UP); CHECK(!strcmp(input(), "echo first"));
    console_key_press(CK_UP); CHECK(!strcmp(input(), "echo first"));
    console_key_press(CK_DOWN); console_key_press(CK_DOWN); CHECK(!strcmp(input(), "draft"));
}

static void test_complete(void) {
    const char *s[32];
    type("p_s"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "p_speed "));
    type("p"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "p_"));
    CHECK(console_suggestions(s, 32) == 3);
    console_key_press(CK_TAB); CHECK(!strcmp(input(), "p_count"));
    CHECK(console_suggestions(s, 32) == 3);
    console_key_press(CK_TAB); CHECK(!strcmp(input(), "p_flag"));
    console_key_press(CK_TAB); console_key_press(CK_TAB); CHECK(!strcmp(input(), "p_count"));
    type("give ir"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "give iron_"));
    console_key_press(CK_TAB); CHECK(!strcmp(input(), "give iron_ingot"));
    type("echo x; give st"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "echo x; give stone "));
    type("give club"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "give \"wooden club\" "));
    type("set r_"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "set r_fov "));
    CHECK(console_suggestions(s, 32) == 0);
    type("bind f1"); CHECK(console_suggestions(s, 32) == 4);
    type(""); CHECK(console_suggestions(s, 32) == 0);
    type("zzz"); console_key_press(CK_TAB); CHECK(!strcmp(input(), "zzz"));
}

static void test_scroll(void) {
    const char *l[10];
    console_exec("clear");
    CHECK(console_lines(l, 10) == 0);
    for (int i = 0; i < 1500; i++) console_print("line %d", i);
    CHECK(console_lines(l, 10) == 10 && !strcmp(l[9], "line 1499") && !strcmp(l[0], "line 1490"));
    console_key_press(CK_PAGE_UP);
    CHECK(console_lines(l, 10) == 10 && !strcmp(l[9], "line 1490"));
    console_print("new"); CHECK(console_lines(l, 10) == 10 && !strcmp(l[9], "line 1490"));
    for (int i = 0; i < 400; i++) { console_key_press(CK_PAGE_UP); console_lines(l, 10); }
    CHECK(!strcmp(l[0], "line 501"));
    for (int i = 0; i < 400; i++) console_key_press(CK_PAGE_DOWN);
    CHECK(console_lines(l, 10) == 10 && !strcmp(l[9], "new"));
    console_exec("filter LINE 12");
    CHECK(console_lines(l, 10) == 10 && !strcmp(l[9], "line 1299"));
    console_exec("filter");
    log_msg("from the %s", "log"); CHECK(!strcmp(last_line(), "from the log"));
    console_print("a\nb"); CHECK(console_lines(l, 2) == 2 && !strcmp(l[0], "a") && !strcmp(l[1], "b"));
    char wide[900];
    for (int i = 0; i < 898; i += 2) memcpy(wide + i, "é", 2);
    wide[898] = 0;
    console_exec("clear"); console_print("%s", wide);
    CHECK(console_lines(l, 10) == 4 && strlen(l[0]) == 254);
}

static void test_files(void) {
    const char *path = "build/tests/console.cfg";
    CHECK(!console_exec("bind f5 \"echo \\\"a; b\\\"\"; bind 30 give; alias hi \"echo hello\"; p_speed 1.1; r_fov 80"));
    CHECK(!strcmp(console_bound(KEY_F5), "echo \"a; b\"") && !strcmp(console_bound(KEY_A), "give") && !console_bound(KEY_B) && !console_bound(-1) && !console_bound(99999));
    CHECK(!cvar_save(path));
    FILE *f = fopen(path, "rb");
    char text[4096] = "";
    if (f) { text[fread(text, 1, sizeof text - 1, f)] = 0; fclose(f); }
    CHECK(strstr(text, "set p_speed 1.1\n") && !strstr(text, "r_fov") && strstr(text, "history \"echo second\""));
    console_exec("p_speed 2; bind f5 \"\"; bind a \"\"; alias hi \"\"");
    CHECK(!console_bound(KEY_F5));
    CHECK(!console_exec_file(path) && v_speed == 1.1f && console_bound(KEY_F5) && !strcmp(console_bound(KEY_F5), "echo \"a; b\"") && !console_exec("hi"));
    CHECK(!strcmp(last_line(), "hello"));
    f = fopen("build/tests/self.cfg", "wb");
    if (f) { fputs("exec build/tests/self.cfg\nexec build/tests/self.cfg\n", f); fclose(f); }
    CHECK(console_exec("exec build/tests/self.cfg") == -1);
    CHECK(console_exec("exec build/tests/missing.cfg") == -1);
    CHECK(!console_exec("find speed") && !console_exec("help") && !console_exec("help set") && console_exec("help nothing") == -1);
}

static void test_fuzz(void) {
    rng r = rng_seed(5);
    static const char *const bits[] = { "\"", ";", "\\", " ", "set ", "p_", "give ", "alias ", "x", "é", "漢", "1e9", "\n", "bind ", "#", "echo ", "get " };
    for (int i = 0; i < 40000; i++) {
        const u32 k = rng_below(&r, 40);
        if (k < COUNT(bits)) console_text(bits[k]);
        else console_key_press((console_key)rng_below(&r, CK_CLEAR_LINE + 1));
        const char *s[8];
        console_suggestions(s, 8);
        if (k == 30) { char line[64]; int n = 0; while (n < 60 && rng_below(&r, 20)) n += snprintf(line + n, sizeof line - (size_t)n, "%s", bits[rng_below(&r, COUNT(bits))]); line[63] = 0; if (n) console_exec(line); }
        int cur;
        const char *in = console_input(&cur);
        CHECK(cur >= 0 && cur <= (int)strlen(in) && ((u8)in[cur] & 0xc0) != 0x80);
        if (g_fails > 10) return;
    }
}

int main(void) {
    console_init();
    cvar_register(vars, COUNT(vars));
    cmd_register("give", "ITEM [COUNT]", "adds an item", CVAR_CHEAT, c_give, complete_items);
    test_exec();
    test_edit();
    test_complete();
    test_scroll();
    test_files();
    test_fuzz();
    printf("console: %s\n", g_fails ? "FAILED" : "ok");
    return g_fails != 0;
}
