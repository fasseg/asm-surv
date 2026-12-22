/* The multiplayer screens without a screen: text fields, addresses, the server file, chat, words for failures. */
#include "ui/online_data.h"
#include "ui/textedit.h"
#include "net/secure.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

static int failed;
#define CHECK(x) do { if (!(x)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #x); failed++; } } while (0)
#define SAME(a, b) do { if (strcmp((a), (b))) { printf("%s:%d: '%s' is not '%s'\n", __FILE__, __LINE__, (a), (b)); failed++; } } while (0)
enum { PORT = 24642 };

static void test_edit(void) {
    char b[16] = "";
    text_edit e = { 0 };
    int from, to;
    CHECK(te_insert(&e, b, sizeof b, "Gr\xc3\xbc\xc3\x9f" "e") == 7); SAME(b, "Gr\xc3\xbc\xc3\x9f" "e");
    te_apply(&e, b, TE_LEFT, 0); te_apply(&e, b, TE_LEFT, 0); CHECK(e.cursor == 4);
    CHECK(te_apply(&e, b, TE_BACKSPACE, 0)); SAME(b, "Gr\xc3\x9f" "e"); CHECK(e.cursor == 2);
    CHECK(te_apply(&e, b, TE_DELETE, 0)); SAME(b, "Gre");
    te_apply(&e, b, TE_END, 0); CHECK(!te_apply(&e, b, TE_DELETE, 0));
    te_apply(&e, b, TE_HOME, 0); CHECK(!te_apply(&e, b, TE_BACKSPACE, 0));
    te_apply(&e, b, TE_RIGHT, 1); te_apply(&e, b, TE_RIGHT, 1); CHECK(te_selection(&e, &from, &to) == 2 && from == 0 && to == 2);
    te_insert(&e, b, sizeof b, "TR"); SAME(b, "TRe");
    te_apply(&e, b, TE_ALL, 0); CHECK(te_selection(&e, &from, &to) == 3);
    te_apply(&e, b, TE_LEFT, 0); CHECK(e.cursor == 0 && e.anchor == 0);        /* a selection collapses to its side */
    te_apply(&e, b, TE_ALL, 0); te_apply(&e, b, TE_BACKSPACE, 0); SAME(b, "");
    /* Never over the end, never half a letter */
    CHECK(te_insert(&e, b, sizeof b, "0123456789abcdefgh") == 15 || strlen(b) == 15); SAME(b, "0123456789abcde");
    CHECK(!te_insert(&e, b, sizeof b, "x"));
    te_apply(&e, b, TE_BACKSPACE, 0); CHECK(!te_insert(&e, b, sizeof b, "\xc3\xbc")); SAME(b, "0123456789abcd");
    /* A selection gives its room to what replaces it */
    te_apply(&e, b, TE_ALL, 0); CHECK(te_insert(&e, b, sizeof b, "0123456789ABCDE") == 15); SAME(b, "0123456789ABCDE");
    /* Control characters, broken UTF-8 and letters without a picture don't get in */
    b[0] = 0; e = (text_edit){ 0 };
    te_insert(&e, b, sizeof b, "a\n\t\x1b\x7f\xff\xc3\xe2\x82" "b\xe4\xb8\xad"); SAME(b, "ab");
    char w[64] = "one two  three.four";
    e = (text_edit){ 19, 19 };
    te_apply(&e, w, TE_WORD_BACKSPACE, 0); SAME(w, "one two  three.");
    te_apply(&e, w, TE_WORD_BACKSPACE, 0); te_apply(&e, w, TE_WORD_BACKSPACE, 0); SAME(w, "one two  ");
    te_apply(&e, w, TE_WORD_BACKSPACE, 0); SAME(w, "one ");
    te_apply(&e, w, TE_HOME, 0); te_apply(&e, w, TE_WORD_DELETE, 0); SAME(w, "");
    snprintf(w, sizeof w, "one two"); e = (text_edit){ 5, 5 };
    te_apply(&e, w, TE_WORD, 0); CHECK(te_selection(&e, &from, &to) == 3 && from == 4);
    te_apply(&e, w, TE_WORD_LEFT, 0); CHECK(e.cursor == 4); te_apply(&e, w, TE_WORD_LEFT, 0); CHECK(e.cursor == 0); te_apply(&e, w, TE_WORD_RIGHT, 0); CHECK(e.cursor == 4);
    /* The text changed behind the cursor's back */
    snprintf(w, sizeof w, "\xc3\xbc"); e = (text_edit){ 99, 1 }; te_fix(&e, w); CHECK(e.cursor == 2 && e.anchor == 0);
    /* Whatever happens in whatever order, the text stays sound */
    rng r = rng_seed(5);
    char t[24] = ""; e = (text_edit){ 0 };
    for (int i = 0; i < 200000; i++) {
        if (rng_below(&r, 3)) te_apply(&e, t, (text_op)rng_below(&r, TE_WORD + 1), (int)rng_below(&r, 2));
        else { char in[8]; for (int k = 0; k < 7; k++) in[k] = (char)rng_below(&r, 256); in[7] = 0; if (rng_below(&r, 2)) snprintf(in, sizeof in, "\xc3\xa4 b."); te_insert(&e, t, sizeof t, in); }
        for (const char *p = t; *p;) if (!text_printable(text_next(&p))) { CHECK(!"broken text"); return; }
        if (strlen(t) >= sizeof t || e.cursor < 0 || e.cursor > (int)strlen(t) || ((u8)t[e.cursor] & 0xc0) == 0x80) { CHECK(!"broken cursor"); return; }
    }
}

static void address(const char *in, address_state want, const char *text) {
    server_address a;
    const char *why = 0;
    char out[ADDRESS_TEXT];
    const address_state got = address_parse(&a, in, PORT, &why);
    if (got != want) { printf("address '%s': %d, not %d (%s)\n", in, got, want, why); failed++; return; }
    if (got == ADDRESS_WRONG || got == ADDRESS_UNFINISHED) CHECK(why && why[0]);
    if (got != ADDRESS_OK) return;
    address_text(&a, PORT, out, sizeof out);
    SAME(out, text);
    server_address again;                                  /* what we write we also read */
    CHECK(address_parse(&again, out, PORT, 0) == ADDRESS_OK && again.port == a.port && !strcmp(again.host, a.host));
}
static void test_address(void) {
    address("", ADDRESS_EMPTY, 0); address("   ", ADDRESS_EMPTY, 0);
    address("192.168.1.20", ADDRESS_OK, "192.168.1.20"); address(" 192.168.1.20:24642 ", ADDRESS_OK, "192.168.1.20"); address("10.0.0.1:7777", ADDRESS_OK, "10.0.0.1:7777");
    address("192.168.1", ADDRESS_UNFINISHED, 0); address("192.168.1.", ADDRESS_UNFINISHED, 0); address("192.168.1.256", ADDRESS_WRONG, 0); address("1.2.3.4.5", ADDRESS_WRONG, 0);
    address("1..2", ADDRESS_WRONG, 0); address("192.168.1:80", ADDRESS_WRONG, 0);
    address("Example.ORG", ADDRESS_OK, "example.org"); address("example.org:1", ADDRESS_OK, "example.org:1"); address("example.org.", ADDRESS_OK, "example.org"); address("my_pc-2", ADDRESS_OK, "my_pc-2");
    address("example.org:", ADDRESS_UNFINISHED, 0); address("example.org:0", ADDRESS_WRONG, 0); address("example.org:65535", ADDRESS_OK, "example.org:65535"); address("example.org:65536", ADDRESS_WRONG, 0);
    address("example.org:99999999999999999999", ADDRESS_WRONG, 0); address("example.org:12a", ADDRESS_WRONG, 0); address("example.org:-5", ADDRESS_WRONG, 0);
    address(":7777", ADDRESS_WRONG, 0); address("-bad", ADDRESS_WRONG, 0); address("bad-", ADDRESS_UNFINISHED, 0); address("a b", ADDRESS_WRONG, 0); address("http://x", ADDRESS_WRONG, 0); address("m\xc3\xbcll.de", ADDRESS_WRONG, 0);
    address("[::1]", ADDRESS_OK, "[::1]"); address("[::1]:7777", ADDRESS_OK, "[::1]:7777"); address("::1", ADDRESS_OK, "[::1]"); address("2001:DB8::7", ADDRESS_OK, "[2001:db8::7]");
    address("[fe80::1%eth0]:5", ADDRESS_OK, "[fe80::1%eth0]:5"); address("[fe80::1%]", ADDRESS_UNFINISHED, 0);
    address("[::1", ADDRESS_UNFINISHED, 0); address("[", ADDRESS_UNFINISHED, 0); address("[::1]x", ADDRESS_WRONG, 0); address("[::1]:", ADDRESS_UNFINISHED, 0); address("[::g]", ADDRESS_WRONG, 0); address("[]", ADDRESS_WRONG, 0);
    address("[1.2.3.4]", ADDRESS_UNFINISHED, 0);
    char longest[400];
    memset(longest, 'a', sizeof longest); longest[399] = 0; address(longest, ADDRESS_WRONG, 0);
    for (int i = 60; i < 399; i += 60) longest[i] = '.';
    longest[200] = 0; address(longest, ADDRESS_WRONG, 0);
    longest[100] = 0; address(longest, ADDRESS_OK, longest);
    rng r = rng_seed(9);
    static const char set[] = "[]:.%0129afzG- \xc3\xbc";
    for (int i = 0; i < 200000; i++) {
        char t[24];
        const int n = (int)rng_below(&r, 23);
        for (int k = 0; k < n; k++) t[k] = set[rng_below(&r, sizeof set - 1)];
        t[n] = 0;
        server_address a;
        char out[ADDRESS_TEXT];
        if (address_parse(&a, t, PORT, 0) != ADDRESS_OK) continue;
        address_text(&a, PORT, out, sizeof out);
        CHECK(address_parse(&a, out, PORT, 0) == ADDRESS_OK);
    }
}

static social_book book, other;
static void read_text(const char *s) { book_read(&book, s, strlen(s), PORT); }
static void test_book(void) {
    char dir[] = "/tmp/asm-surv-ui-XXXXXX", path[64], aside[80], key[65] = "";
    if (!mkdtemp(dir)) { CHECK(!"no temporary folder"); return; }
    snprintf(path, sizeof path, "%s/multiplayer.cfg", dir); snprintf(aside, sizeof aside, "%s.damaged", path);
    CHECK(!book_load(&book, path, PORT) && !book.server_count && book.host.slots == 8 && !book.host.pvp && !book.host.raze && book.host.port == PORT);
    snprintf(book.me, sizeof book.me, "J\xc3\xbcrgen");
    server_entry *e = book_add(&book, "example.org");
    snprintf(e->name, sizeof e->name, "Shelter = home"); snprintf(e->password, sizeof e->password, " a=b # c "); e->joined = 100; e->favourite = 1; e->has_key = 1;
    for (int i = 0; i < SERVER_KEY; i++) e->key[i] = (u8)(i * 7);
    e = book_add(&book, "[::1]:5"); e->joined = 200;
    CHECK(book_add(&book, "example.org") == &book.servers[0] && book.server_count == 2);
    book_mute(&book, 0xfedcba9876543210ull, "Troll", 1); book_mute(&book, 0, "Nameless", 1);
    CHECK(!book_save(&book, path));
    struct stat st;
    CHECK(!stat(path, &st) && (st.st_mode & 0777) == 0600);
    CHECK(!book_load(&other, path, PORT) && !other.bad_lines && other.server_count == 2);
    SAME(other.me, "J\xc3\xbcrgen"); SAME(other.servers[0].address, "[::1]:5"); SAME(other.servers[1].name, "Shelter = home"); SAME(other.servers[1].password, " a=b # c ");
    CHECK(other.servers[1].has_key && other.servers[1].key[31] == (u8)(31 * 7) && other.servers[1].favourite && !other.servers[0].favourite);
    CHECK(book_muted(&other, 0xfedcba9876543210ull, "another name") && book_muted(&other, 0, "Nameless") && !book_muted(&other, 5, "Nameless") && !book_muted(&other, 0, "Troll"));
    book_mute(&other, 0, "Nameless", 0); CHECK(!book_muted(&other, 0, "Nameless") && other.mute_count == 1);
    CHECK(access(aside, F_OK));

    /* Damage: what is sound stays, the rest is counted */
    for (int i = 0; i < 64; i++) key[i] = "0123456789abcdef"[i % 16];
    char t[4096];
    snprintf(t, sizeof t, "me=\x1b[31mRed\x07\nhost.slots=9999\nhost.port=0\nnonsense\n[server]\naddress=bad address\nname=x\n[server]\naddress=good.org\r\nkey=%s\njoined=-5\nfavourite=7\ncolour=blue\n"
        "[server]\naddress=GOOD.org:24642\nname=twice\n[server]\naddress=k.org\nkey=12\n[mute]\n[mute]\nid=zz\nname=Eve\n", key);
    read_text(t);
    SAME(book.me, "[31mRed"); CHECK(book.host.slots == 8 && book.host.port == PORT && book.bad_lines == 12);
    CHECK(book.server_count == 2 && book.mute_count == 1);
    e = book_find(&book, "good.org"); CHECK(e && e->has_key && !e->joined && !e->favourite && !e->name[0]);
    e = book_find(&book, "k.org"); CHECK(e && !e->has_key);
    CHECK(!book_save(&book, path) && !access(aside, F_OK) && !book.bad_lines);
    read_text(""); CHECK(!book.server_count);
    read_text("[server]"); CHECK(!book.server_count && book.bad_lines == 1);
    char *big = malloc(100000);
    memset(big, 'x', 100000); book_read(&book, big, 100000, PORT); CHECK(book.bad_lines == 1);
    memset(big, 0, 100000); book_read(&book, big, 100000, PORT); CHECK(book.bad_lines == 1);
    /* Random damage to a good file never breaks anything */
    FILE *f = fopen(path, "rb");
    const size_t n = f ? fread(big, 1, 50000, f) : 0;
    if (f) fclose(f);
    CHECK(n > 100);
    rng r = rng_seed(3);
    char *hurt = malloc(n + 1);
    for (int i = 0; i < 20000; i++) {
        memcpy(hurt, big, n);
        for (u32 k = rng_below(&r, 6) + 1; k; k--) hurt[rng_below(&r, (u32)n)] = (char)rng_below(&r, 256);
        book_read(&book, hurt, rng_below(&r, 4) ? n : rng_below(&r, (u32)n), PORT);
        CHECK(book.host.slots >= 2 && book.host.slots <= 128 && book.server_count <= 3);
        for (const char *p = book.me; *p;) CHECK(text_printable(text_next(&p)));
        server_address a;
        for (int k = 0; k < book.server_count; k++) CHECK(address_parse(&a, book.servers[k].address, PORT, 0) == ADDRESS_OK);
    }
    free(hurt); free(big);
    /* Full: the oldest without a star goes, a favourite never does */
    book_reset(&book, PORT);
    for (int i = 0; i < BOOK_SERVERS; i++) { snprintf(t, sizeof t, "h%d", i); e = book_add(&book, t); e->joined = 1000 + i; e->favourite = i != 40 && i != 50; }
    CHECK(book_add(&book, "new1") && !book_find(&book, "h40") && book_find(&book, "h50"));
    book_find(&book, "new1")->favourite = 1;
    CHECK(book_add(&book, "new2") && !book_find(&book, "h50"));
    book_find(&book, "new2")->favourite = 1;
    CHECK(!book_add(&book, "new3") && book.server_count == BOOK_SERVERS);
    book_sort(&book); SAME(book.servers[0].address, "h127");
    for (int i = 0; i < BOOK_MUTES + 5; i++) book_mute(&book, (u64)i + 1, "x", 1);
    CHECK(book.mute_count == BOOK_MUTES && !book_muted(&book, 1, "") && book_muted(&book, BOOK_MUTES + 5, ""));
    CHECK(book_save(&book, "/nowhere/at/all"));
    unlink(path); unlink(aside); rmdir(dir);
}

static void test_chat(void) {
    char out[32];
    text_clean(out, sizeof out, "  hello \t\n  there\x1b[2J \x01 "); SAME(out, "hello there [2J");
    text_clean(out, sizeof out, "%s%n %d"); SAME(out, "%s%n %d");
    text_clean(out, sizeof out, "a\xe2\x80\xae" "b\xe4\xb8\xad\xff"); SAME(out, "a?b??");      /* no turning the line around, no broken bytes */
    CHECK(text_clean(out, sizeof out, "\n\t \x01") == 0); SAME(out, "");
    CHECK(text_clean(out, 4, "ab\xc3\xbc") == 2); SAME(out, "ab");
    CHECK(text_clean(out, 5, "ab\xc3\xbc") == 4);
    CHECK(text_clean(out, 1, "x") == 0);
    static chat_log log;
    CHECK(!chat_back(&log, 0) && !chat_add(&log, CHAT_ALL, "Eve", " \n ", 0, 0) && !log.total);
    CHECK(chat_add(&log, CHAT_ALL, "\x02", "quit; god 1", 0, 1)); SAME(chat_back(&log, 0)->name, "?"); SAME(chat_back(&log, 0)->text, "quit; god 1");
    char huge[5000];
    memset(huge, 'W', sizeof huge); huge[4999] = 0;
    chat_add(&log, CHAT_CREW, huge, huge, 1, 2);
    CHECK(strlen(chat_back(&log, 0)->text) == CHAT_TEXT - 1 && strlen(chat_back(&log, 0)->name) == PLAYER_NAME - 1);
    for (int i = 0; i < CHAT_LINES + 10; i++) { snprintf(out, sizeof out, "%d", i); chat_add(&log, CHAT_NEWS, "", out, 0, 3); }
    SAME(chat_back(&log, 0)->text, "209"); SAME(chat_back(&log, CHAT_LINES - 1)->text, "10"); CHECK(!chat_back(&log, CHAT_LINES));
    chat_rate r;
    chat_rate_reset(&r, 10);
    for (int i = 0; i < CHAT_BURST; i++) CHECK(chat_rate_take(&r, 10));
    CHECK(!chat_rate_take(&r, 10) && fabsf(chat_rate_wait(&r, 11) - 1) < 0.01f && chat_rate_take(&r, 12.01f) && !chat_rate_take(&r, 12.02f));
    CHECK(chat_rate_wait(&r, 1000) == 0); for (int i = 0; i < CHAT_BURST; i++) CHECK(chat_rate_take(&r, 1000)); CHECK(!chat_rate_take(&r, 1000));
}

static void test_failures(void) {
    for (int reason = FAIL_LOCAL; reason < NET_REASONS + 3; reason++) for (int playing = 0; playing < 2; playing++) {
        const failure f = failure_of(reason, playing);
        CHECK(f.title && f.title[0] && f.what && f.what[0] && f.todo);
        if (reason > NET_OK && reason < NET_REASONS) CHECK(f.todo[0] && (reason == NET_CLOSED || strcmp(f.title, failure_of(NET_OK, 0).title)));
        for (const char *s = f.todo; *s;) CHECK(text_printable(text_next(&s)));
    }
    u8 key[SERVER_KEY];
    char a[40], b[40];
    for (int i = 0; i < SERVER_KEY; i++) key[i] = (u8)i;
    fingerprint(key, a, b);
    SAME(a, "0001 0203 0405 0607 0809 0a0b 0c0d 0e0f"); SAME(b, "1011 1213 1415 1617 1819 1a1b 1c1d 1e1f");
}

int main(void) {
    test_edit();
    test_address();
    test_book();
    test_chat();
    test_failures();
    printf(failed ? "online ui: %d failed\n" : "online ui: all good\n", failed);
    return failed != 0;
}
