/* Texture upload in portions, and offsets beyond 4 GiB. Builds a sparse pak of more than 4 GiB from a good
 * one: its real textures move above the 4 GiB mark and behind large empty ones, so they travel in later
 * portions. The picture must stay the same, the validation layer silent. Then the same file at every texture
 * detail, on a device declared full, and with damage above 4 GiB.
 * Usage: test_big_pak good.pak OUTPUT_DIR, next to demo and test_textures. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <libgen.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

enum { ROW = 32, MATERIAL = 64, BC7 = 145, MAX_ROWS = 256 };
typedef struct row { uint32_t w, h, mips, format; uint64_t off, size; } row;
static char bin[400], big[512], path_a[512], path_b[512];
static const char *out;
static uint8_t *good;
static uint64_t good_size, new_table, size;
static uint32_t total;
static int fd, failed;

static uint64_t get(const uint8_t *p, int bytes) { uint64_t v = 0; memcpy(&v, p, (size_t)bytes); return v; }
static void put(uint64_t at, uint64_t v, int bytes) { if (pwrite(fd, &v, (size_t)bytes, (off_t)at) != bytes) { perror("pwrite"); exit(2); } }
static uint64_t at_big(uint64_t at, int bytes) { uint64_t v = 0; if (pread(fd, &v, (size_t)bytes, (off_t)at) != bytes) { perror("pread"); exit(2); } return v; }
static uint64_t chain(uint32_t s) { uint64_t n = 0; for (;; s = s > 1 ? s / 2 : 1) { n += (uint64_t)((s + 3) / 4) * ((s + 3) / 4) * 16; if (s == 1) return n; } }
static uint32_t mips(uint32_t s) { uint32_t n = 1; for (; s > 1; s /= 2) n++; return n; }
static const char *in_out(char *to, const char *name) { snprintf(to, 512, "%s/%s", out, name); return to; }

static char *slurp(const char *path, uint64_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    const long len = ftell(f);
    rewind(f);
    char *p = malloc((size_t)len + 1);
    if (fread(p, 1, (size_t)len, f) != (size_t)len) { perror(path); exit(2); }
    p[len] = 0;
    fclose(f);
    if (n) *n = (uint64_t)len;
    return p;
}
static int same(const char *a, const char *b) {
    uint64_t na = 0, nb = 0;
    char *pa = slurp(a, &na), *pb = slurp(b, &nb);
    const int eq = pa && pb && na == nb && !memcmp(pa, pb, na);
    free(pa); free(pb);
    return eq;
}
/* One of the programs next to this one, at most two minutes. Its exit code, 124 when it was stopped */
static int run(const char *program, const char *log, const char *const args[]) {
    const pid_t pid = fork();
    if (pid < 0) { perror("fork"); exit(2); }
    if (!pid) {
        char exe[512];
        const char *argv[16] = { exe };
        int n = 1;
        snprintf(exe, sizeof exe, "%s/%s", bin, program);
        for (; args[n - 1] && n < 15; n++) argv[n] = args[n - 1];
        argv[n] = 0;
        const int to = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (to < 0) _exit(126);
        dup2(to, 1); dup2(to, 2);
        alarm(120);
        execv(exe, (char *const *)argv);
        _exit(127);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 124;
}
static void lines(const char *log) {       /* what went wrong, in short */
    char *text = slurp(log, 0);
    int shown = 0;
    for (char *l = text ? strtok(text, "\n") : 0; l && shown < 5; l = strtok(0, "\n"))
        if (!strncmp(l, "vulkan:", 7) || strstr(l, "fatal") || strstr(l, "FAIL")) { printf("  %.300s\n", l); shown++; }
    free(text);
}

/* sizes of empty textures, with a 0 where the real ones go */
static void build(const char *name, const uint32_t *sizes, int n) {
    static row table[MAX_ROWS];
    const uint32_t count = (uint32_t)get(good + 24, 4), materials = (uint32_t)get(good + 20, 4);
    const uint64_t materials_off = get(good + 56, 8), textures_off = get(good + 64, 8);
    uint64_t at = (1ull << 32) + 4096;
    uint32_t shift = 0;
    int seen = 0;
    total = 0;
    if (ftruncate(fd, 0) || pwrite(fd, good, good_size, 0) != (ssize_t)good_size) { perror(big); exit(2); }
    for (int i = 0; i < n; i++) {
        if (sizes[i]) {
            table[total++] = (row){ sizes[i], sizes[i], mips(sizes[i]), BC7, at, chain(sizes[i]) };
            at += chain(sizes[i]);
            shift += !seen;
            continue;
        }
        seen = 1;
        for (uint32_t t = 0; t < count && total < MAX_ROWS; t++) {
            const uint8_t *e = good + textures_off + t * ROW;
            const uint64_t off = get(e + 16, 8), len = get(e + 24, 8);
            if (pwrite(fd, good + off, len, (off_t)at) != (ssize_t)len) { perror(big); exit(2); }
            table[total++] = (row){ (uint32_t)get(e, 4), (uint32_t)get(e + 4, 4), (uint32_t)get(e + 8, 4), (uint32_t)get(e + 12, 4), at, len };
            at += len;
        }
    }
    new_table = at = (at + 63) / 64 * 64;
    for (uint32_t i = 0; i < total; i++, at += ROW) {
        put(at, table[i].w, 4); put(at + 4, table[i].h, 4); put(at + 8, table[i].mips, 4); put(at + 12, table[i].format, 4);
        put(at + 16, table[i].off, 8); put(at + 24, table[i].size, 8);
    }
    size = (at + 63) / 64 * 64;
    if (ftruncate(fd, (off_t)size)) { perror(big); exit(2); }
    put(24, total, 4); put(64, new_table, 8); put(80, size, 8);
    for (uint32_t i = 0; i < materials; i++) for (int k = 48; k < 64; k += 4) {
        const uint64_t o = materials_off + i * MATERIAL + (uint64_t)k, t = get(good + o, 4);
        if (t != 0xffffffffu) put(o, t + shift, 4);
    }
    const char *log = in_out(path_a, "big.log"), *shot = in_out(path_b, "big.ppm");
    char first[512];
    if (!run("demo", log, (const char *[]){ "--headless", "--scene", big, "--validate", "--shot", shot, 0 }) && same(in_out(first, "good.ppm"), shot))
        printf("big pak, %s, %llu MiB: same picture\n", name, (unsigned long long)(size >> 20));
    else { failed = 1; printf("big pak, %s: FAIL\n", name); lines(log); }
}

/* Damage must be seen. Patched in place and put back: the file is too large to copy around */
static void refused(const char *name, uint64_t at, uint64_t value, int bytes) {
    const uint64_t old = at_big(at, bytes);
    put(at, value, bytes);
    const int rc = run("demo", in_out(path_a, "big.log"), (const char *[]){ "--headless", "--scene", big, "--frames", "3", 0 });
    if (rc != 1) { printf("big pak, %s: FAIL (exit %d)\n", name, rc); failed = 1; }
    put(at, old, bytes);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: test_big_pak good.pak OUTPUT_DIR\n"); return 2; }
    out = argv[2];
    char self[400];
    snprintf(self, sizeof self, "%s", argv[0]);
    snprintf(bin, sizeof bin, "%s", dirname(self));
    mkdir(out, 0755);
    good = (uint8_t *)slurp(argv[1], &good_size);
    if (!good) { perror(argv[1]); return 2; }
    in_out(big, "big.pak");
    fd = open(big, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) { perror(big); return 2; }
    char first[512], log[512];
    run("demo", in_out(log, "good.log"), (const char *[]){ "--headless", "--shot", in_out(first, "good.ppm"), 0 });

    /* Each 4096 fills a part of the staging buffer, so the parts go round more than once, before and after the real ones */
    build("three parts in turn", (const uint32_t[]){ 4096, 4096, 2048, 4096, 0, 2048, 4096, 2048, 4096, 4096, 1024 }, 11);
    /* Its large textures are cut down and come back, in place. A device declared tight gets smaller ones, a full one the reason */
    char *text;
    if (!run("test_textures", in_out(log, "detail.log"), (const char *[]){ big, out, 0 })) printf("big pak, texture detail: ok\n");
    else { failed = 1; printf("big pak, texture detail: FAIL\n"); lines(log); }
    int rc = run("test_textures", in_out(log, "tight.log"), (const char *[]){ big, out, "--tight", 0 });
    text = slurp(log, 0);
    if (!rc && text && strstr(text, "loading smaller ones")) printf("big pak, tight device: ok\n");
    else { failed = 1; printf("big pak, tight device: FAIL\n"); lines(log); }
    free(text);
    rc = run("test_textures", in_out(log, "full.log"), (const char *[]){ big, out, "--full", 0 });
    text = slurp(log, 0);
    const char *room = text ? strstr(text, "no room for ") : 0;
    if (rc == 1 && room && strstr(room, " more of ") && strstr(text, "fatal: out of GPU memory")) printf("big pak, full device: ok\n");
    else { failed = 1; printf("big pak, full device: FAIL (exit %d)\n", rc); lines(log); }
    free(text);
    /* One texture larger than the staging buffer: a single part, grown to hold it */
    build("one grown part", (const uint32_t[]){ 4096, 0, 8192, 2048 }, 4);

    const uint64_t last = new_table + (total - 1) * ROW;
    refused("texture data past the end", last + 16, size - 64, 8);
    refused("texture data wraps around", last + 16, 0 - 64ull, 8);
    refused("texture data size", new_table + 24, at_big(new_table + 24, 8) + 16, 8);
    refused("texture data size above 4 GiB", last + 24, (1ull << 32) + at_big(last + 24, 8), 8);
    refused("texture table above the file", 64, new_table + (1ull << 32), 8);
    refused("texture count", 24, total + 1, 4);
    refused("file size below 4 GiB", 80, size - (1ull << 32), 8);
    refused("indices above the file", 40, at_big(40, 8) + (1ull << 33), 8);
    if (run("demo", in_out(log, "big.log"), (const char *[]){ "--headless", "--scene", big, "--frames", "3", 0 })) { printf("big pak, restored: FAIL\n"); failed = 1; }
    close(fd);
    unlink(big);
    if (!failed) printf("big pak: ok\n");
    return failed;
}
